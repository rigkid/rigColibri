#include "ColibriWindow.h"

#include "ColibriHttp.h"
#include "ColibriPaths.h"
#include "core/RigKitEngine.h"
#include "ecs/MEcs.h"

#include <chrono>
#include <imgui.h>
#include <spdlog/spdlog.h>
#include <thread>

namespace rigkit {
namespace {

/** @brief Read a JSON string field; null / missing / wrong type -> @p fallback (no throw). */
std::string jsonString(const json& obj, const char* key, const std::string& fallback = {}) {
	if (!obj.is_object() || !obj.contains(key) || obj[key].is_null() || !obj[key].is_string()) {
		return fallback;
	}
	return obj[key].get<std::string>();
}

json jsonObject(const json& obj, const char* key) {
	if (!obj.is_object() || !obj.contains(key) || !obj[key].is_object()) {
		return json::object();
	}
	return obj[key];
}

double jsonNumber(const json& obj, const char* key, double fallback = 0.0) {
	if (!obj.is_object() || !obj.contains(key) || obj[key].is_null()) {
		return fallback;
	}
	if (obj[key].is_number()) {
		return obj[key].get<double>();
	}
	return fallback;
}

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

const char* prefixFor(ColibriTranscriptLine::Kind kind) {
	switch (kind) {
	case ColibriTranscriptLine::Kind::System:
		return "[sys] ";
	case ColibriTranscriptLine::Kind::User:
		return "You: ";
	case ColibriTranscriptLine::Kind::Assistant:
		return "Colibri: ";
	case ColibriTranscriptLine::Kind::Thought:
		return "[think] ";
	case ColibriTranscriptLine::Kind::Tool:
		return "[tool] ";
	case ColibriTranscriptLine::Kind::Error:
		return "[err] ";
	}
	return "";
}

} // namespace

ColibriWindow::ColibriWindow(const std::string& title) : ImGuiPanel(title) {
	m_chat.setPhase(ColibriPhase::NoRuntime);
}

void ColibriWindow::setWorkspace(const std::string& workspace) {
	m_workspace = workspace;
	m_chat.setWorkspace(workspace);
}

void ColibriWindow::setFixedPort(int port) {
	m_fixedPort = port;
}

void ColibriWindow::setGenLimits(int maxTokens, int contextTokens) {
	m_maxTokens = maxTokens > 0 ? maxTokens : 512;
	m_contextTokens = contextTokens > 0 ? contextTokens : 4096;
	m_chat.setMaxTokens(m_maxTokens);
	m_runtime.setContextTokens(m_contextTokens);
}

void ColibriWindow::setGpuDevices(const std::string& devices) {
	m_runtime.setGpuDevices(devices);
}

void ColibriWindow::setBackend(const std::string& backend) {
	m_runtime.setBackend(backend);
}

std::uint16_t ColibriWindow::claimPort() const {
	if (m_fixedPort > 0 && m_fixedPort < 65536) {
		return static_cast<std::uint16_t>(m_fixedPort);
	}
	return colibriClaimFreePort();
}

void ColibriWindow::refreshPhase() {
	if (!ColibriPaths::runtimePresent()) {
		m_chat.setPhase(ColibriPhase::NoRuntime);
		m_chat.setStatusText("Runtime missing - rebuild with rigcolibri_deploy");
		return;
	}
	if (!m_runtime.prepare()) {
		m_chat.setPhase(ColibriPhase::Error);
		m_chat.setStatusText(m_runtime.lastError());
		return;
	}
}

void ColibriWindow::refreshInstalled() {
	std::vector<ColibriModelInfo> installed;
	m_runtime.listInstalledModels(installed);
	{
		std::lock_guard lock(m_listMu);
		m_pendingInstalled = std::move(installed);
		m_havePendingInstalled = true;
	}
}

void ColibriWindow::beginListCatalog() {
	m_chat.setPhase(ColibriPhase::ListingModels);
	m_chat.setStatusText("Listing catalog...");
	m_showCatalog = true;
	std::thread([this]() {
		try {
			std::vector<ColibriModelInfo> catalog;
			if (!m_runtime.listCatalogModels(catalog)) {
				m_chat.setPhase(ColibriPhase::Error);
				m_chat.setStatusText(m_runtime.lastError());
				return;
			}
			{
				std::lock_guard lock(m_listMu);
				m_pendingCatalog = std::move(catalog);
				m_havePendingCatalog = true;
			}
			m_chat.setPhase(ColibriPhase::ChoosingModel);
			m_chat.setStatusText("Pick a catalog model to download into " +
								 ColibriPaths::modelsDir());
		} catch (const std::exception& e) {
			spdlog::error("[rigColibri] catalog list threw: {}", e.what());
			m_chat.setPhase(ColibriPhase::Error);
			m_chat.setStatusText(std::string("catalog list failed: ") + e.what());
		}
	}).detach();
}

void ColibriWindow::cancelDownload() {
	m_downloadEpoch.fetch_add(1);
	m_runtime.cancelModelDownload();
	m_downloadDone = 0.0;
	m_downloadTotal = 0.0;
	{
		std::lock_guard lock(m_listMu);
		m_installPhase.clear();
	}
	refreshInstalled();
	m_chat.setPhase(ColibriPhase::ChoosingModel);
	m_chat.setStatusText("Download cancelled");
}

void ColibriWindow::beginDownload(const std::string& modelId) {
	const std::uint16_t port = claimPort();
	if (port == 0) {
		m_chat.setPhase(ColibriPhase::Error);
		m_chat.setStatusText("could not claim a loopback port");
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
	m_chat.setPhase(ColibriPhase::Downloading);
	m_chat.setStatusText("Downloading " + modelId + "...");
	if (!m_runtime.startModelDownload(modelId, port)) {
		m_chat.setPhase(ColibriPhase::Error);
		m_chat.setStatusText(m_runtime.lastError());
	}
}

void ColibriWindow::beginServeInstalled(const ColibriModelInfo& model) {
	if (model.path.empty()) {
		m_chat.setPhase(ColibriPhase::Error);
		m_chat.setStatusText("installed model has no path");
		return;
	}
	if (m_chat.phase() == ColibriPhase::Starting) {
		return;
	}
	const std::uint16_t port = claimPort();
	if (port == 0) {
		m_chat.setPhase(ColibriPhase::Error);
		m_chat.setStatusText("could not claim a loopback port");
		return;
	}
	m_startCancel = false;
	m_startElapsed = 0.f;
	m_chat.setPhase(ColibriPhase::Starting);
	m_chat.setStatusText("Selecting " + model.id + "...");
	std::thread([this, model, port]() {
		try {
			if (m_startCancel) {
				return;
			}
			if (!m_runtime.selectInstalledModel(model.path, port)) {
				if (!m_startCancel) {
					m_chat.setPhase(ColibriPhase::Error);
					m_chat.setStatusText(m_runtime.lastError());
				}
				return;
			}
			if (m_startCancel) {
				return;
			}
			m_chat.setStatusText(
				"Starting coli (loading the model into RAM can take a while)...");
			if (!m_runtime.startServe()) {
				if (!m_startCancel) {
					m_chat.setPhase(ColibriPhase::Error);
					m_chat.setStatusText(m_runtime.lastError());
				}
				return;
			}
			waitUntilHealthy();
		} catch (const std::exception& e) {
			spdlog::error("[rigColibri] start installed threw: {}", e.what());
			if (!m_startCancel) {
				m_chat.setPhase(ColibriPhase::Error);
				m_chat.setStatusText(std::string("start failed: ") + e.what());
			}
		}
	}).detach();
}

void ColibriWindow::waitUntilHealthy() {
	m_chat.setStatusText("spawned - waiting for engine on port " +
						 std::to_string(m_runtime.port()));
	for (int i = 0; i < 600; ++i) {
		if (m_startCancel) {
			m_runtime.stopServe();
			return;
		}
		std::string detail;
		const auto health = m_runtime.probeHealth(detail);
		m_chat.setStatusText(detail);
		if (health == ColibriRuntime::Health::Ok) {
			json st;
			std::string modelId = m_runtime.modelId();
			std::string backend;
			std::string gpuName;
			if (m_runtime.statusJson(st)) {
				const json server = jsonObject(st, "server");
				const json setup = jsonObject(st, "setup");
				const std::string fromStatus = jsonString(server, "model_id");
				if (!fromStatus.empty()) {
					modelId = fromStatus;
				} else if (modelId.empty()) {
					modelId = jsonString(server, "model");
				}
				backend = jsonString(setup, "backend");
				if (backend.empty()) {
					backend = jsonString(server, "backend");
				}
				gpuName = jsonString(setup, "gpu");
			}
			const auto port = m_runtime.port();
			m_chat.setPort(port);
			m_chat.setModelId(modelId);
			std::string listen = "Local colibri listening on 127.0.0.1:" + std::to_string(port);
			if (!backend.empty()) {
				listen += " [" + backend;
				if (!gpuName.empty() && backend != "cpu") {
					listen += " / " + gpuName;
				}
				listen += "]";
			}
			m_chat.appendLine(ColibriTranscriptLine::Kind::System, listen);
			m_chat.setStatusText(modelId.empty() ? "Ready" : ("Ready - " + modelId));
			// Phase last so the UI never draws Ready with half-updated chat state.
			m_chat.setPhase(ColibriPhase::Ready);
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
	}
	if (!m_startCancel) {
		m_chat.setPhase(ColibriPhase::Error);
		m_chat.setStatusText("coli did not become healthy in time - " + m_chat.statusText());
	}
}

void ColibriWindow::beginServe() {
	if (m_chat.phase() == ColibriPhase::Starting) {
		return;
	}
	m_startCancel = false;
	m_startElapsed = 0.f;
	m_chat.setPhase(ColibriPhase::Starting);
	m_chat.setStatusText("Starting coli (loading the model into RAM can take a while)...");
	std::thread([this]() {
		try {
			if (m_startCancel) {
				return;
			}
			if (!m_runtime.startServe()) {
				if (!m_startCancel) {
					m_chat.setPhase(ColibriPhase::Error);
					m_chat.setStatusText(m_runtime.lastError());
				}
				return;
			}
			waitUntilHealthy();
		} catch (const std::exception& e) {
			spdlog::error("[rigColibri] start threw: {}", e.what());
			if (!m_startCancel) {
				m_chat.setPhase(ColibriPhase::Error);
				m_chat.setStatusText(std::string("start failed: ") + e.what());
			}
		}
	}).detach();
}

void ColibriWindow::cancelStart() {
	m_startCancel = true;
	m_runtime.stopServe();
	refreshInstalled();
	m_chat.setPhase(ColibriPhase::ChoosingModel);
	m_chat.setStatusText("Start cancelled");
}

void ColibriWindow::openModelPicker(bool showCatalog) {
	m_startCancel = true;
	m_runtime.stopServe();
	refreshInstalled();
	m_showCatalog = showCatalog;
	m_chat.setPhase(ColibriPhase::ChoosingModel);
	if (showCatalog) {
		m_chat.setStatusText("Pick a model to download or Start an installed one");
		beginListCatalog();
	} else {
		m_chat.setStatusText("Start another installed model, or download more");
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

	const auto phase = m_chat.phase();
	if (phase == ColibriPhase::Starting) {
		m_startElapsed += engine ? engine->getDeltaTime() : 0.05f;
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
			const bool ok = m_runtime.statusJson(st);
			m_pollBusy = false;
			if (!ok || m_downloadEpoch.load() != epoch ||
				m_chat.phase() != ColibriPhase::Downloading) {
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
				m_chat.setPhase(ColibriPhase::Error);
				m_chat.setStatusText(msg.empty() ? phaseName : msg);
			} else if (phaseName == "ready" || phaseName == "started") {
				if (m_downloadEpoch.load() != epoch ||
					m_chat.phase() != ColibriPhase::Downloading) {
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
	const auto phase = m_chat.phase();
	const std::string status = m_chat.statusText();
	const std::string modelsFolder = ColibriPaths::modelsDir();
	ImGui::TextWrapped("%s", status.c_str());
	ImGui::TextDisabled("Models folder: %s", modelsFolder.c_str());
	ImGui::Separator();

	if (phase == ColibriPhase::NoRuntime || phase == ColibriPhase::Error) {
		if (ImGui::Button("Retry")) {
			refreshPhase();
			if (ColibriPaths::runtimePresent() && m_runtime.prepare()) {
				refreshInstalled();
				m_chat.setPhase(ColibriPhase::ChoosingModel);
				m_chat.setStatusText("Choose an installed model or download another");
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
					ImGui::TextWrapped("%s - %.1f GB (may not fit)", m.id.c_str(),
									   m.downloadGb);
					if (!m.estimateWhere.empty()) {
						ImGui::TextDisabled("%.1f tok/s - %s", m.estimateTokS,
											m.estimateWhere.c_str());
					}
				} else {
					if (ImGui::Button("Download")) {
						beginDownload(m.id);
					}
					ImGui::SameLine();
					const std::string label =
						m.id + (m.recommended ? " (recommended)" : "") + " - " +
						std::to_string(m.downloadGb) + " GB";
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
	const std::string modelId = m_chat.modelId().empty() ? m_runtime.modelId() : m_chat.modelId();
	ImGui::TextWrapped("Model: %s", modelId.empty() ? "(unknown)" : modelId.c_str());
	if (ImGui::Button("Change model...")) {
		m_chat.appendLine(ColibriTranscriptLine::Kind::System,
						  "Stopped serve - pick another installed model");
		openModelPicker(false);
	}
	ImGui::SameLine();
	if (ImGui::Button("Download more...")) {
		m_chat.appendLine(ColibriTranscriptLine::Kind::System,
						  "Stopped serve - catalog opens for download");
		openModelPicker(true);
	}
	ImGui::TextDisabled("Switching reloads the engine (can take minutes on big MoE models).");
#if defined(__aarch64__) || defined(__arm__) || defined(_M_ARM64) || defined(_M_ARM)
	ImGui::TextDisabled(
		"Pi: Colibri is CPU-only here. AI HAT+ 2 LLMs use hailo-ollama (1B-1.5B GenAI zoo), not this pack.");
#endif
	ImGui::Separator();
}

void ColibriWindow::drawTranscript() {
	const auto lines = m_chat.transcriptSnapshot();
	const float footer = footerHeight();
	const float height = ImGui::GetContentRegionAvail().y - footer;
	ImGui::BeginChild("colibri_transcript", ImVec2(0, height > 40.f ? height : 40.f), true);
	for (const auto& line : lines) {
		ImGui::TextWrapped("%s%s", prefixFor(line.kind), line.text.c_str());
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
		m_chat.phase() == ColibriPhase::Ready && !m_chat.busy() && hasText(m_input);
	if ((ImGui::Button("Send") || submitted) && canSend) {
		const std::string text = m_input;
		m_input.clear();
		m_scrollToBottom = true;
		m_chat.sendUser(text);
	}
}

void ColibriWindow::renderContents() {
	if (m_chat.phase() == ColibriPhase::NoRuntime) {
		refreshPhase();
		if (ColibriPaths::runtimePresent() && m_runtime.prepare()) {
			refreshInstalled();
			m_chat.setPhase(ColibriPhase::ChoosingModel);
			m_chat.setStatusText("Choose an installed model or download another");
		}
	}

	const std::string status = m_chat.statusText();
	ImGui::TextDisabled("%s", status.c_str());
	ImGui::Separator();

	const auto phase = m_chat.phase();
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
	if (m_chat.phase() != ColibriPhase::Ready) {
		return;
	}
	drawComposer();
}

float ColibriWindow::footerHeight() const {
	if (m_chat.phase() != ColibriPhase::Ready) {
		return 0.f;
	}
	if (m_chat.hasPendingWrite()) {
		return 64.f;
	}
	return 36.f;
}

} // namespace rigkit
