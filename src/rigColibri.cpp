#include "rigColibri.h"

#include "core/RigKitEngine.h"
#include "core/pack/PackRegistry.h"
#include "core/util/AppPaths.h"
#include "core/util/MSettings.h"
#include "ecs/MEcs.h"
#include "ColibriPaths.h"
#include "ColibriWindow.h"
#include "LlmWorkspaceTools.h"
#include "Mui.h"
#include "rigImGui.h"
#include "rigLlm.h"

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

} // namespace

rigColibri::rigColibri() : rigColibri(Options{}) {}

rigColibri::rigColibri(Options opts)
	: IPack("rigColibri"), m_opts(std::move(opts)), m_backend(std::make_shared<ColibriBackend>()) {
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
	m_backend->setFixedPort(m_prefs.fixedPort);
	if (!m_window) {
		return;
	}
	m_window->setWorkspace(effectiveWorkspace(m_prefs, m_opts.workspace));
	m_window->setGenLimits(m_prefs.maxTokens, m_prefs.contextTokens);
	m_window->setGpuDevices(m_prefs.gpuDevices);
	m_window->setBackend(m_prefs.backend);
}

void rigColibri::addTool(LlmToolDef tool) {
	if (m_window) {
		m_window->chat().addTool(std::move(tool));
	}
}

void rigColibri::registerBuiltinTools() {
	if (!m_window) {
		return;
	}
	m_window->chat().clearTools();
	llmAddWorkspaceTools(m_window->chat(),
						 [this]() { return effectiveWorkspace(m_prefs, m_opts.workspace); });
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
		settings->registerPreferences("rigColibri.agent", "rigColibri", &m_prefs,
									  [this]() { applyPrefsToWindow(); });
		settings->clearDirty();
	}

	if (auto* llm = getPack<rigLlm>("rigLlm")) {
		llm->addBackend(m_backend);
	} else {
		spdlog::warn("[rigColibri] rigLlm is not loaded; the colibri backend is not listed for "
					 "other panels");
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
	m_window->bind(m_backend);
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
	m_backend->stop();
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
