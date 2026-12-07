#include "ColibriWindow.h"

#include "core/RigKitEngine.h"
#include "ecs/MEcs.h"
#include "ColibriJson.h"
#include "ColibriPaths.h"
#include "SelectableText.h"

#include <imgui.h>
#include <chrono>
#include <spdlog/spdlog.h>
#include <thread>

namespace rigkit {
namespace {

int composerResizeCallback(ImGuiInputTextCallbackData* data) {
	if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
		auto* str = static_cast<std::string*>(data->UserData);
		str->resize(static_cast<size_t>(data->BufTextLen));
		data->Buf = str->data();
	}
	return 0;
}

bool hasText(const std::string& text) {
	return text.find_first_not_of(" \t\n\r") != std::string::npos;
}

const char* prefixFor(LlmTranscriptLine::Kind kind) {
	switch (kind) {
	case LlmTranscriptLine::Kind::System:
		return "[sys] ";
	case LlmTranscriptLine::Kind::User:
		return "You: ";
	case LlmTranscriptLine::Kind::Assistant:
		return "Colibri: ";
	case LlmTranscriptLine::Kind::Thought:
		return "[think] ";
	case LlmTranscriptLine::Kind::Tool:
		return "[tool] ";
	case LlmTranscriptLine::Kind::Error:
		return "[err] ";
	}
	return "";
}

} // namespace

ColibriWindow::ColibriWindow(const std::string& title) : ImGuiPanel(title) {}

void ColibriWindow::bind(std::shared_ptr<ColibriBackend> backend) {
	m_backend = std::move(backend);
	m_chat.setEndpointSource([b = m_backend](LlmEndpoint& out) { return b->endpoint(out); });
	m_chat.setSampling(0.7f, 0.95f, m_maxTokens);
}

ColibriPhase ColibriWindow::colibriPhase() const {
	std::lock_guard lock(m_stateMu);
	return m_phase;
}

void ColibriWindow::setColibriPhase(ColibriPhase phase) {
	std::lock_guard lock(m_stateMu);
	m_phase = phase;
}

std::string ColibriWindow::colibriStatus() const {
	std::lock_guard lock(m_stateMu);
	return m_status;
}

void ColibriWindow::setColibriStatus(std::string text) {
	std::lock_guard lock(m_stateMu);
	m_status = std::move(text);
}

void ColibriWindow::setWorkspace(const std::string& workspace) {
	m_workspace = workspace;
}

void ColibriWindow::setGenLimits(int maxTokens, int contextTokens) {
	m_maxTokens = maxTokens > 0 ? maxTokens : 512;
	m_contextTokens = contextTokens > 0 ? contextTokens : 4096;
	m_chat.setSampling(0.7f, 0.95f, m_maxTokens);
	runtime().setContextTokens(m_contextTokens);
}

void ColibriWindow::setGpuDevices(const std::string& devices) {
	runtime().setGpuDevices(devices);
}

void ColibriWindow::setBackend(const std::string& backend) {
	runtime().setBackend(backend);
}

void ColibriWindow::refreshPhase() {
	if (!ColibriPaths::runtimePresent()) {
		setColibriPhase(ColibriPhase::NoRuntime);
		setColibriStatus("Runtime missing - rebuild with rigcolibri_deploy");
		return;
	}
	if (!runtime().prepare()) {
		setColibriPhase(ColibriPhase::Error);
		setColibriStatus(runtime().lastError());
		return;
	}
}

void ColibriWindow::refreshInstalled() {
	std::vector<ColibriModelInfo> installed;
	m_backend->rescan(installed);
	{
		std::lock_guard lock(m_listMu);
		m_pendingInstalled = std::move(installed);
		m_havePendingInstalled = true;
	}
}

void ColibriWindow::beginListCatalog() {
	setColibriPhase(ColibriPhase::ListingModels);
	setColibriStatus("Listing catalog...");
	m_showCatalog = true;
	std::thread([this]() {
		try {
			std::vector<ColibriModelInfo> catalog;
			if (!runtime().listCatalogModels(catalog)) {
				setColibriPhase(ColibriPhase::Error);
				setColibriStatus(runtime().lastError());
				return;
			}
			{
				std::lock_guard lock(m_listMu);
				m_pendingCatalog = std::move(catalog);
				m_havePendingCatalog = true;
			}
			setColibriPhase(ColibriPhase::ChoosingModel);
			setColibriStatus("Pick a catalog model to download into " + ColibriPaths::modelsDir());
		} catch (const std::exception& e) {
			spdlog::error("[rigColibri] catalog list threw: {}", e.what());
			setColibriPhase(ColibriPhase::Error);
			setColibriStatus(std::string("catalog list failed: ") + e.what());
		}
	}).detach();
}

void ColibriWindow::cancelDownload() {
	m_downloadEpoch.fetch_add(1);
	runtime().cancelModelDownload();
	m_downloadDone = 0.0;
	m_downloadTotal = 0.0;
	{
		std::lock_guard lock(m_listMu);
		m_installPhase.clear();
	}
	refreshInstalled();
	setColibriPhase(ColibriPhase::ChoosingModel);
	setColibriStatus("Download cancelled");
}

void ColibriWindow::beginDownload(const std::string& modelId) {
	const std::uint16_t port = m_backend->claimPort();
	if (port == 0) {
		setColibriPhase(ColibriPhase::Error);
		setColibriStatus("could not claim a loopback port");
		return;
	}
	m_downloadEpoch.fetch_add(1);
	m_downloadModel = modelId;
	m_downloadDone = 0.0;
	m_downloadTotal = 0.0;
	{
		std::lock_guard lock(m_listMu);
		m_installPhase.clear();
	}
	setColibriPhase(ColibriPhase::Downloading);
	setColibriStatus("Downloading " + modelId + "...");
	if (!runtime().startModelDownload(modelId, port)) {
		setColibriPhase(ColibriPhase::Error);
		setColibriStatus(runtime().lastError());
	}
}

void ColibriWindow::beginServeInstalled(const ColibriModelInfo& model) {
	if (model.path.empty()) {
		setColibriPhase(ColibriPhase::Error);
		setColibriStatus("installed model has no path");
		return;
	}
	if (colibriPhase() == ColibriPhase::Starting) {
		return;
	}
	m_startElapsed = 0.f;
	setColibriPhase(ColibriPhase::Starting);
	setColibriStatus("Selecting " + model.id + "...");
	if (!m_backend->start(model.path)) {
		setColibriPhase(ColibriPhase::Error);
		setColibriStatus(m_backend->status().detail);
	}
}

void ColibriWindow::beginServe() {
	if (colibriPhase() == ColibriPhase::Starting) {
		return;
	}
	m_startElapsed = 0.f;
	setColibriPhase(ColibriPhase::Starting);
	setColibriStatus("Starting coli (loading the model into RAM can take a while)...");
	// Empty model: the downloaded model is already in setup.json.
	if (!m_backend->start({})) {
		setColibriPhase(ColibriPhase::Error);
		setColibriStatus(m_backend->status().detail);
	}
}
void ColibriWindow::cancelStart() {
	m_backend->stop();
	refreshInstalled();
	setColibriPhase(ColibriPhase::ChoosingModel);
	setColibriStatus("Start cancelled");
}

void ColibriWindow::openModelPicker(bool showCatalog) {
	m_backend->stop();
	refreshInstalled();
	m_showCatalog = showCatalog;
	setColibriPhase(ColibriPhase::ChoosingModel);
	if (showCatalog) {
		setColibriStatus("Pick a model to download or Start an installed one");
		beginListCatalog();
	} else {
		setColibriStatus("Start another installed model, or download more");
	}
}

void ColibriWindow::tick() {
	auto* engine = getEngine();
	auto* ecs = engine ? engine->getECSManager() : nullptr;
	m_chat.pollTools(ecs);

	{
		std::lock_guard lock(m_listMu);
		if (m_havePendingInstalled) {
			m_installed = std::move(m_pendingInstalled);
			m_havePendingInstalled = false;
		}
		if (m_havePendingCatalog) {
			m_catalog = std::move(m_pendingCatalog);
			m_havePendingCatalog = false;
		}
	}

	const auto phase = colibriPhase();
	if (phase == ColibriPhase::Starting) {
		m_startElapsed += engine ? engine->getDeltaTime() : 0.05f;
		const LlmBackendStatus st = m_backend->status();
		if (st.ready) {
			std::string listen = "Local colibri listening";
			LlmEndpoint ep;
			if (m_backend->endpoint(ep)) {
				listen += " on 127.0.0.1:" + std::to_string(ep.port);
			}
			if (st.actualBackend != "unavailable" && !st.actualBackend.empty()) {
				listen += " [" + st.actualBackend;
				if (!st.actualDevice.empty() && st.actualBackend != "cpu") {
					listen += " / " + st.actualDevice;
				}
				listen += "]";
			}
			m_chat.appendLine(LlmTranscriptLine::Kind::System, listen);
			setColibriStatus(st.detail);
			setColibriPhase(ColibriPhase::Ready);
		} else if (!st.pending) {
			setColibriStatus(st.detail);
			setColibriPhase(ColibriPhase::Error);
		} else {
			setColibriStatus(st.detail);
		}
		return;
	}
	if (phase != ColibriPhase::Downloading) {
		m_statusPollAccum = 0.f;
		return;
	}

	m_statusPollAccum += engine ? engine->getDeltaTime() : 0.05f;
	if (m_statusPollAccum < 2.0f || m_pollBusy) {
		return;
	}
	m_statusPollAccum = 0.f;
	const auto epoch = m_downloadEpoch.load();
	m_pollBusy = true;
	std::thread([this, epoch]() {
		try {
			json st;
			const bool ok = runtime().statusJson(st);
			m_pollBusy = false;
			if (!ok || m_downloadEpoch.load() != epoch ||
				colibriPhase() != ColibriPhase::Downloading) {
				return;
			}
			const json install = jsonObject(st, "install");
			const std::string phaseName = jsonString(install, "phase");
			m_downloadDone = jsonNumber(install, "done");
			m_downloadTotal = jsonNumber(install, "total");
			const std::string msg = jsonString(install, "message");
			{
				std::lock_guard lock(m_listMu);
				m_installPhase = phaseName;
			}
			if (phaseName == "error" || phaseName == "interrupted") {
				m_downloadEpoch.fetch_add(1);
				setColibriPhase(ColibriPhase::Error);
				setColibriStatus(msg.empty() ? phaseName : msg);
			} else if (phaseName == "ready" || phaseName == "started") {
				if (m_downloadEpoch.load() != epoch ||
					colibriPhase() != ColibriPhase::Downloading) {
					return;
				}
				m_downloadEpoch.fetch_add(1);
				refreshInstalled();
				beginServe();
			}
		} catch (const std::exception& e) {
			m_pollBusy = false;
			spdlog::error("[rigColibri] download poll threw: {}", e.what());
		}
	}).detach();
}

void ColibriWindow::drawInstall() {
	const auto phase = colibriPhase();
	const std::string status = colibriStatus();
	const std::string modelsFolder = ColibriPaths::modelsDir();
	selectableTextWrapped("##colibri_install_status", status);
	selectableText("##colibri_models_folder", "Models folder: " + modelsFolder, true);
	ImGui::Separator();

	if (phase == ColibriPhase::NoRuntime || phase == ColibriPhase::Error) {
		if (ImGui::Button("Retry")) {
			refreshPhase();
			if (ColibriPaths::runtimePresent() && runtime().prepare()) {
				refreshInstalled();
				setColibriPhase(ColibriPhase::ChoosingModel);
				setColibriStatus("Choose an installed model or download another");
			}
		}
		return;
	}

	if (phase == ColibriPhase::NoModel || phase == ColibriPhase::ChoosingModel) {
		ImGui::TextUnformatted("Installed on this machine:");
		if (m_installed.empty()) {
			ImGui::TextDisabled("None yet");
		} else {
			for (const auto& m : m_installed) {
				ImGui::PushID(("inst-" + m.id).c_str());
				if (ImGui::Button("Start")) {
					beginServeInstalled(m);
				}
				ImGui::SameLine();
				ImGui::TextWrapped("%s", m.name.empty() ? m.id.c_str() : m.name.c_str());
				ImGui::PopID();
			}
		}

		ImGui::Separator();
		if (!m_showCatalog) {
			if (ImGui::Button("Download more models...")) {
				beginListCatalog();
			}
			ImGui::SameLine();
			if (ImGui::Button("Refresh installed")) {
				refreshInstalled();
			}
		} else {
			ImGui::TextUnformatted("Catalog:");
			ImGui::Checkbox("Show models that may not fit", &m_showUnfitCatalog);
			for (const auto& m : m_catalog) {
				if (!m.fits && !m_showUnfitCatalog) {
					continue;
				}
				ImGui::PushID(("cat-" + m.id).c_str());
				if (m.installed) {
					if (ImGui::Button("Start")) {
						beginServeInstalled(m);
					}
					ImGui::SameLine();
					ImGui::TextWrapped("%s (installed)", m.id.c_str());
				} else if (!m.fits) {
					if (ImGui::Button("Download")) {
						beginDownload(m.id);
					}
					ImGui::SameLine();
					ImGui::TextWrapped("%s - %.1f GB (may not fit)", m.id.c_str(), m.downloadGb);
					if (!m.estimateWhere.empty()) {
						ImGui::TextDisabled("%.1f tok/s - %s", m.estimateTokS,
											m.estimateWhere.c_str());
					}
				} else {
					if (ImGui::Button("Download")) {
						beginDownload(m.id);
					}
					ImGui::SameLine();
					const std::string label = m.id + (m.recommended ? " (recommended)" : "") +
											  " - " + std::to_string(m.downloadGb) + " GB";
					ImGui::TextWrapped("%s", label.c_str());
					if (!m.estimateWhere.empty()) {
						ImGui::TextDisabled("%.1f tok/s - %s", m.estimateTokS,
											m.estimateWhere.c_str());
					}
				}
				ImGui::PopID();
			}
			if (ImGui::Button("Refresh catalog")) {
				beginListCatalog();
			}
			ImGui::SameLine();
			if (ImGui::Button("Hide catalog")) {
				m_showCatalog = false;
			}
		}
		return;
	}

	if (phase == ColibriPhase::ListingModels) {
		ImGui::TextUnformatted("Listing catalog...");
		return;
	}

	if (phase == ColibriPhase::Starting) {
		ImGui::TextWrapped("%s", status.c_str());
		ImGui::TextDisabled("Elapsed %.0fs - first load maps the model into RAM/VRAM",
							static_cast<double>(m_startElapsed));
		ImGui::ProgressBar(-1.f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 0));
		if (ImGui::Button("Cancel")) {
			cancelStart();
		}
		return;
	}

	if (phase == ColibriPhase::Downloading) {
		std::string installPhase;
		{
			std::lock_guard lock(m_listMu);
			installPhase = m_installPhase;
		}
		const double done = m_downloadDone.load();
		const double total = m_downloadTotal.load();
		ImGui::Text("Model: %s", m_downloadModel.c_str());
		ImGui::Text("Phase: %s", installPhase.c_str());
		if (total > 0.0) {
			const float frac = static_cast<float>(done / total);
			ImGui::ProgressBar(frac, ImVec2(-1, 0));
			ImGui::Text("%.0f / %.0f MB", done / (1024.0 * 1024.0), total / (1024.0 * 1024.0));
		} else {
			ImGui::ProgressBar(-1.f * static_cast<float>(ImGui::GetTime()), ImVec2(-1, 0));
		}
		if (ImGui::Button("Cancel")) {
			cancelDownload();
		}
	}
}

void ColibriWindow::drawReadyModelBar() {
	const std::string modelId = m_backend->status().loadedModel;
	ImGui::TextWrapped("Model: %s", modelId.empty() ? "(unknown)" : modelId.c_str());
	if (ImGui::Button("Change model...")) {
		m_chat.appendLine(LlmTranscriptLine::Kind::System,
						  "Stopped serve - pick another installed model");
		openModelPicker(false);
	}
	ImGui::SameLine();
	if (ImGui::Button("Download more...")) {
		m_chat.appendLine(LlmTranscriptLine::Kind::System,
						  "Stopped serve - catalog opens for download");
		openModelPicker(true);
	}
	ImGui::TextDisabled("Switching reloads the engine (can take minutes on big MoE models).");
#if defined(__aarch64__) || defined(__arm__) || defined(_M_ARM64) || defined(_M_ARM)
	ImGui::TextDisabled("Pi: Colibri is CPU-only here. AI HAT+ 2 LLMs use hailo-ollama (1B-1.5B "
						"GenAI zoo), not this pack.");
#endif
	ImGui::Separator();
}

void ColibriWindow::drawTranscript() {
	const auto lines = m_chat.transcriptSnapshot();
	const float footer = footerHeight();
	const float height = ImGui::GetContentRegionAvail().y - footer;
	ImGui::BeginChild("colibri_transcript", ImVec2(0, height > 40.f ? height : 40.f), true);
	for (size_t i = 0; i < lines.size(); ++i) {
		ImGui::PushID(static_cast<int>(i));
		selectableTextWrapped("##line", std::string(prefixFor(lines[i].kind)) + lines[i].text);
		ImGui::PopID();
	}
	if (m_scrollToBottom || m_chat.busy()) {
		ImGui::SetScrollHereY(1.0f);
		m_scrollToBottom = false;
	}
	ImGui::EndChild();
}

void ColibriWindow::drawComposer() {
	if (m_chat.hasPendingWrite()) {
		const auto pending = m_chat.pendingWrite();
		ImGui::TextWrapped("Allow write: %s", pending.summary.c_str());
		if (ImGui::Button("Allow")) {
			m_chat.answerPendingWrite(true);
		}
		ImGui::SameLine();
		if (ImGui::Button("Deny")) {
			m_chat.answerPendingWrite(false);
		}
		return;
	}

	if (m_input.capacity() < 256) {
		m_input.reserve(256);
	}
	ImGui::SetNextItemWidth(-70.f);
	const ImGuiInputTextFlags flags =
		ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_EnterReturnsTrue;
	const bool submitted =
		ImGui::InputText("##colibri_input", m_input.data(), m_input.capacity() + 1, flags,
						 composerResizeCallback, &m_input);

	ImGui::SameLine();
	const bool canSend =
		colibriPhase() == ColibriPhase::Ready && !m_chat.busy() && hasText(m_input);
	if ((ImGui::Button("Send") || submitted) && canSend) {
		const std::string text = m_input;
		m_input.clear();
		m_scrollToBottom = true;
		m_chat.sendUser(text);
	}
}

void ColibriWindow::renderContents() {
	if (colibriPhase() == ColibriPhase::NoRuntime) {
		refreshPhase();
		if (ColibriPaths::runtimePresent() && runtime().prepare()) {
			refreshInstalled();
			setColibriPhase(ColibriPhase::ChoosingModel);
			setColibriStatus("Choose an installed model or download another");
		}
	}

	const std::string status = colibriStatus();
	selectableText("##colibri_header_status", status, true);
	ImGui::Separator();

	const auto phase = colibriPhase();
	if (phase == ColibriPhase::Downloading || phase == ColibriPhase::Starting ||
		phase == ColibriPhase::ChoosingModel || phase == ColibriPhase::NoModel ||
		phase == ColibriPhase::ListingModels || phase == ColibriPhase::Error ||
		phase == ColibriPhase::NoRuntime) {
		drawInstall();
		return;
	}

	drawReadyModelBar();
	drawTranscript();
}

void ColibriWindow::renderFooter() {
	if (colibriPhase() != ColibriPhase::Ready) {
		return;
	}
	drawComposer();
}

float ColibriWindow::footerHeight() const {
	if (colibriPhase() != ColibriPhase::Ready) {
		return 0.f;
	}
	if (m_chat.hasPendingWrite()) {
		return 64.f;
	}
	return 36.f;
}

} // namespace rigkit
