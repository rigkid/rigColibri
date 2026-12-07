#include "ColibriBackend.h"

#include "ColibriJson.h"
#include "ColibriPaths.h"
#include "LlmHttp.h"

#include <chrono>
#include <filesystem>
#include <spdlog/spdlog.h>

namespace rigkit {
namespace fs = std::filesystem;

ColibriBackend::~ColibriBackend() {
	stop();
}

std::uint16_t ColibriBackend::claimPort() const {
	const int fixed = m_fixedPort.load();
	if (fixed > 0 && fixed < 65536) {
		return static_cast<std::uint16_t>(fixed);
	}
	return llmClaimFreePort();
}

void ColibriBackend::rescan(std::vector<ColibriModelInfo>& out) {
	m_runtime.listInstalledModels(out);
	std::lock_guard lock(m_mu);
	m_installed.clear();
	for (const auto& m : out) {
		m_installed.push_back(m.id);
	}
}

LlmBackendStatus ColibriBackend::status() const {
	LlmBackendStatus s;
	s.backendId = id();
	s.label = "Colibri (local)";
	s.requestedBackend = "auto";
	s.actualBackend = "unavailable";

	std::lock_guard lock(m_mu);
	s.pending = m_pending;
	s.ready = m_ready;
	s.running = m_pending || m_ready;
	s.loadedModel = m_modelId;
	s.detail = m_detail;
	if (!ColibriPaths::runtimePresent()) {
		s.detail = "Runtime missing - rebuild with rigcolibri_deploy";
		return s;
	}
	s.available = true;
	if (m_ready) {
		s.actualBackend = m_actualBackend.empty() ? "cpu" : m_actualBackend;
		s.actualDevice = m_actualDevice;
	}
	if (s.detail.empty()) {
		s.detail = "Ready to start";
	}
	return s;
}

std::vector<std::string> ColibriBackend::modelChoices() const {
	std::lock_guard lock(m_mu);
	return m_installed;
}

void ColibriBackend::setDetail(const std::string& detail) {
	std::lock_guard lock(m_mu);
	m_detail = detail;
}

void ColibriBackend::fail(const std::string& why) {
	std::lock_guard lock(m_mu);
	m_pending = false;
	m_ready = false;
	m_detail = why;
}

void ColibriBackend::joinWorker() {
	if (m_worker.joinable()) {
		m_worker.join();
	}
}

bool ColibriBackend::start(const std::string& model) {
	if (!ColibriPaths::runtimePresent()) {
		fail("Runtime missing - rebuild with rigcolibri_deploy");
		return false;
	}
	{
		std::lock_guard lock(m_mu);
		if (m_pending) {
			return true; // a start is already under way
		}
	}
	stop();

	const std::uint16_t port = model.empty() ? 0 : claimPort();
	if (!model.empty() && port == 0) {
		fail("could not claim a loopback port");
		return false;
	}
	m_cancel = false;
	{
		std::lock_guard lock(m_mu);
		m_pending = true;
		m_ready = false;
		m_port = 0;
		m_detail = model.empty() ? "Starting coli..." : "Selecting " + model + "...";
	}
	m_worker = std::thread([this, model, port]() { startWorker(model, port); });
	return true;
}

void ColibriBackend::startWorker(std::string model, std::uint16_t port) {
	try {
		if (!model.empty()) {
			// Accept an installed model directory, or an id from modelChoices().
			std::string dir = fs::is_directory(model) ? model : std::string{};
			if (dir.empty()) {
				std::vector<ColibriModelInfo> installed;
				m_runtime.listInstalledModels(installed);
				for (const auto& m : installed) {
					if (m.id == model || m.name == model) {
						dir = m.path;
						break;
					}
				}
			}
			if (dir.empty()) {
				fail("Model '" + model + "' is not installed");
				return;
			}
			if (m_cancel) {
				return;
			}
			if (!m_runtime.selectInstalledModel(dir, port)) {
				if (!m_cancel) {
					fail(m_runtime.lastError());
				}
				return;
			}
		}
		if (m_cancel) {
			return;
		}
		setDetail("Starting coli (loading the model into RAM can take a while)...");
		if (!m_runtime.startServe()) {
			if (!m_cancel) {
				fail(m_runtime.lastError());
			}
			return;
		}
		waitUntilHealthy();
	} catch (const std::exception& e) {
		spdlog::error("[rigColibri] start threw: {}", e.what());
		if (!m_cancel) {
			fail(std::string("start failed: ") + e.what());
		}
	}
}

void ColibriBackend::waitUntilHealthy() {
	setDetail("spawned - waiting for engine on port " + std::to_string(m_runtime.port()));
	for (int i = 0; i < 600; ++i) {
		if (m_cancel) {
			m_runtime.stopServe();
			return;
		}
		std::string detail;
		const auto health = m_runtime.probeHealth(detail);
		setDetail(detail);
		if (health == ColibriRuntime::Health::Ok) {
			std::string modelId = m_runtime.modelId();
			std::string backend;
			std::string gpuName;
			json st;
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
			std::lock_guard lock(m_mu);
			m_port = m_runtime.port();
			m_modelId = modelId;
			m_actualBackend = backend;
			m_actualDevice = backend == "cpu" ? "CPU" : gpuName;
			m_detail = modelId.empty() ? "Ready" : "Ready - " + modelId;
			m_pending = false;
			m_ready = true; // last, so a reader never sees ready with half-filled fields
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
	}
	if (!m_cancel) {
		std::string last;
		{
			std::lock_guard lock(m_mu);
			last = m_detail;
		}
		fail("coli did not become healthy in time - " + last);
	}
}

void ColibriBackend::stop() {
	m_cancel = true;
	m_runtime.stopServe();
	joinWorker();
	std::lock_guard lock(m_mu);
	if (m_pending || m_ready) {
		m_pending = false;
		m_ready = false;
		m_detail = "Stopped";
	}
}

bool ColibriBackend::endpoint(LlmEndpoint& out) const {
	std::lock_guard lock(m_mu);
	if (!m_ready || m_port == 0) {
		return false;
	}
	out.host = "127.0.0.1";
	out.port = m_port;
	out.model = m_modelId.empty() ? "colibri" : m_modelId;
	return true;
}

} // namespace rigkit
