#include "rigColibri.h"

#include "CodeBridge.h"
#include "ColibriPaths.h"
#include "ColibriWindow.h"
#include "Mui.h"
#include "core/RigKitEngine.h"
#include "core/pack/PackRegistry.h"
#include "core/util/AppPaths.h"
#include "core/util/MSettings.h"
#include "ecs/MEcs.h"
#include "rigImGui.h"

#include <memory>
#include <spdlog/spdlog.h>

namespace rigkit {
namespace {

std::string effectiveWorkspace(const ColibriPrefs& prefs, const std::string& seed) {
	if (!prefs.workspace.empty()) {
		return prefs.workspace;
	}
	if (!seed.empty()) {
		return seed;
	}
	return AppPaths::getUserDataDir();
}

bool pathUnderRoot(const std::string& root, const std::string& absPath) {
	const std::string r = CodeBridge::normalizePath(root);
	const std::string p = CodeBridge::normalizePath(absPath);
	if (p == r) {
		return true;
	}
#if defined(_WIN32)
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	if (p.size() <= r.size()) {
		return false;
	}
	if (p.compare(0, r.size(), r) != 0) {
		return false;
	}
	return p[r.size()] == sep;
}

} // namespace

rigColibri::rigColibri() : rigColibri(Options{}) {}

rigColibri::rigColibri(Options opts) : IPack("rigColibri"), m_opts(std::move(opts)) {
	m_prefs.workspace = m_opts.workspace;
	// Prefill so Preferences shows the shared default; empty still means default.
	m_prefs.modelsDir = ColibriPaths::defaultModelsDir();
	ColibriPaths::setModelsDir(m_prefs.modelsDir);
#if defined(__aarch64__) || defined(__arm__) || defined(_M_ARM64) || defined(_M_ARM)
	// Pi floor: Colibri archive is CPU-only; Hailo does not accelerate GGUF.
	m_prefs.backend = "cpu";
	m_prefs.gpuDevices = "none";
	m_prefs.contextTokens = 2048;
	m_prefs.maxTokens = 256;
#endif
}

void rigColibri::applyPrefsToWindow() {
	ColibriPaths::setModelsDir(m_prefs.modelsDir);
	if (!m_window) {
		return;
	}
	m_window->setWorkspace(effectiveWorkspace(m_prefs, m_opts.workspace));
	m_window->setFixedPort(m_prefs.fixedPort);
	m_window->setGenLimits(m_prefs.maxTokens, m_prefs.contextTokens);
	m_window->setGpuDevices(m_prefs.gpuDevices);
	m_window->setBackend(m_prefs.backend);
}

void rigColibri::addTool(ColibriToolDef tool) {
	if (m_window) {
		m_window->chat().addTool(std::move(tool));
	}
}

void rigColibri::registerBuiltinTools() {
	if (!m_window) {
		return;
	}
	m_window->chat().clearTools();

	ColibriToolDef readTool;
	readTool.name = "read_text_file";
	readTool.description = "Read a UTF-8 text file under the workspace (live CCode buffer preferred).";
	readTool.needsConfirm = false;
	readTool.parameters = {{"type", "object"},
						  {"properties",
						   {{"path", {{"type", "string"}}},
							{"line", {{"type", "integer"}}},
							{"limit", {{"type", "integer"}}}}},
						  {"required", json::array({"path"})}};
	readTool.fn = [this](MEcs& ecs, const json& args, std::string& err) -> std::string {
		const std::string path = args.value("path", "");
		const std::string root = effectiveWorkspace(m_prefs, m_opts.workspace);
		if (path.empty() || !pathUnderRoot(root, path)) {
			err = "path outside workspace";
			return {};
		}
		const int line = args.value("line", 0);
		const int limit = args.value("limit", 0);
		auto text = CodeBridge::readText(ecs, path, line, limit);
		if (!text) {
			err = "file not found: " + path;
			return {};
		}
		return *text;
	};
	m_window->chat().addTool(std::move(readTool));

	ColibriToolDef writeTool;
	writeTool.name = "write_text_file";
	writeTool.description = "Write a UTF-8 text file under the workspace (updates CCode + disk).";
	writeTool.needsConfirm = true;
	writeTool.parameters = {{"type", "object"},
						   {"properties",
							{{"path", {{"type", "string"}}}, {"content", {{"type", "string"}}}}},
						   {"required", json::array({"path", "content"})}};
	writeTool.fn = [this](MEcs& ecs, const json& args, std::string& err) -> std::string {
		const std::string path = args.value("path", "");
		const std::string content = args.value("content", "");
		const std::string root = effectiveWorkspace(m_prefs, m_opts.workspace);
		if (path.empty() || !pathUnderRoot(root, path)) {
			err = "path outside workspace";
			return {};
		}
		if (!CodeBridge::writeText(ecs, path, content)) {
			err = "write failed: " + path;
			return {};
		}
		return "ok";
	};
	m_window->chat().addTool(std::move(writeTool));
}

bool rigColibri::init() {
	spdlog::info("[rigColibri] init - runtimePresent={}", ColibriPaths::runtimePresent());
	return true;
}

void rigColibri::setup() {
	auto* engine = getEngine();
	if (!engine) {
		return;
	}

	if (auto* settings = engine->getSettingsManager()) {
		settings->registerPreferences("rigColibri.agent", "rigColibri", &m_prefs, [this]() {
			applyPrefsToWindow();
		});
		settings->clearDirty();
	}

	if (!m_opts.registerWindow) {
		return;
	}

	Mui* mui = authorMui(*engine);
	auto* wm = mui ? mui->getWindowManager() : nullptr;
	if (!wm) {
		spdlog::warn("[rigColibri] no Mui - skip Colibri window (need rigImGui)");
		return;
	}
	if (wm->getWindow<ColibriWindow>("Colibri")) {
		m_window = wm->getWindow<ColibriWindow>("Colibri").get();
	} else {
		auto win = wm->createWindow<ColibriWindow>();
		m_window = win.get();
	}
	applyPrefsToWindow();
	registerBuiltinTools();

	if (auto* ui = engine->getUiManager()) {
		ui->registerViewAction("Colibri", [wm]() {
			if (!wm) {
				return;
			}
			const bool vis = wm->getWindowVisibility("Colibri");
			wm->setWindowVisible("Colibri", !vis);
		});
	}

	if (m_opts.windowVisible) {
		wm->showWindow("Colibri");
	}

	if (auto* ecs = engine->getECSManager()) {
		ecs->registerSystem("rigColibri.tick", SystemPhase::Update, [this]() {
			if (m_window) {
				m_window->tick();
			}
		});
	}

	spdlog::info("[rigColibri] setup - window registered");
}

void rigColibri::cleanup() {
	if (auto* engine = getEngine()) {
		if (auto* settings = engine->getSettingsManager()) {
			settings->unregisterPreferences("rigColibri.agent");
		}
	}
	if (m_window) {
		m_window->runtime().stopServe();
	}
	m_window = nullptr;
}

} // namespace rigkit

namespace {
struct rigColibriRegistrar {
	rigColibriRegistrar() {
		rigkit::PackRegistry::instance().addFactory("rigColibri", []() {
			return std::shared_ptr<rigkit::IPack>(std::make_shared<rigkit::rigColibri>());
		});
	}
};
static rigColibriRegistrar rigColibri_auto_reg;
} // namespace
