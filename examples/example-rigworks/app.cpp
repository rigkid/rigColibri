#include "app.h"

#include "rendering/U_gladGlfw.h"
#include "core/RigKitEngine.h"
#include "core/pack/MPack.h"
#include "core/util/AppPaths.h"
#include "core/util/CommandLineArgs.h"
#include "ecs/MEcs.h"
#include "packs/rigAcp/src/rigAcp.h"
#include "packs/rigColibri/src/rigColibri.h"
#include "packs/rigComponent/src/rig/create.h"
#include "packs/rigComponent/src/rigComponent.h"
#include "packs/rigImGui/src/rigImGui.h"
#include "packs/rigLlm/src/rigLlm.h"
#include "packs/rigLlmComponent/src/rigLlmComponent.h"
#include "packs/rigProject/src/rigProject.h"
#include "packs/rigSystems/src/rigSystems.h"
#include "CProject.h"
#include "ColibriWindow.h"
#include "DocumentEnvelope.h"
#include "Mui.h"
#include "RigWorksTools.h"

#include <cstdlib>
#include <iostream>
#include <spdlog/spdlog.h>
#include <string>

void ColibriRigWorksApp::parseCommandLineArgs(const rigkit::CommandLineArgs& args) {
	IApp::parseCommandLineArgs(args);
	if (args.hasFlag("smoke") || args.hasFlag("smoke-rigworks")) {
		m_smoke = true;
	}
	if (args.hasFlag("help") || args.hasFlag("h")) {
		std::cout << "example-rigworks - Colibri grounded in RigWorks with live entity tools\n\n"
				  << "  --smoke   Run headless tool + .rig export self-test and exit 0\n"
				  << "  --help\n";
		std::exit(0);
	}
}

void ColibriRigWorksApp::setup() {
	spdlog::info("example-rigworks - Colibri + RigWorks entity builder");
	m_engine->setClearColor(0.09f, 0.10f, 0.13f, 1.0f);

	auto* packs = m_engine->getPackManager();
	if (!packs) {
		m_failed = true;
		return;
	}

	packs->registerPack<rigkit::rigComponent>();
	packs->registerPack<rigkit::rigProject>();
	packs->registerPack<rigkit::rigSystems>();
	packs->registerPack<rigkit::rigImGui>();
	packs->registerPack<rigkit::rigAcp>();
	packs->registerPack<rigkit::rigLlmComponent>();
	packs->registerPack<rigkit::rigLlm>();

	rigkit::rigColibri::Options opts;
	opts.registerWindow = true;
	opts.windowVisible = true;
	opts.workspace = AppPaths::getUserDataDir();
	packs->registerPack(std::make_shared<rigkit::rigColibri>(opts));

	packs->initAll();
	packs->setupAll();

	auto* ecs = m_engine->getECSManager();
	auto project = packs->getPack<rigkit::rigProject>();
	auto colibri = packs->getPack<rigkit::rigColibri>();
	auto llm = packs->getPack<rigkit::rigLlm>();
	if (!ecs || !project || !colibri) {
		spdlog::error("example-rigworks: required packs missing");
		m_failed = true;
		return;
	}

	// Bind one document envelope so rig_export_document / rig_save_document emit valid .rig JSON.
	const entt::entity docEntity = ecs->createEntity("RigWorks Scene");
	rigkit::ecs::CProject doc;
	doc.title = "RigWorks Colibri Scene";
	doc.defaultUnit = "px";
	ecs->addComponent(docEntity, doc);
	rigkit::project::bindDocument(ecs->registry(), docEntity);

	// Starter composition in the central canvas so the scene is inspectable immediately.
	const entt::entity starter = rig::makeGroup(*ecs, {480.f, 240.f, 0.f}, "starter-badge");
	const entt::entity plate =
		rig::makeRect(*ecs, -90.f, -55.f, 180.f, 110.f,
					  rig::fillAndStroke(0.18f, 0.24f, 0.34f, 0.45f, 0.65f, 0.95f, 2.f), "plate");
	const entt::entity sun =
		rig::makeCircle(*ecs, -32.f, 0.f, 26.f, rig::fill(0.95f, 0.62f, 0.22f), "sun");
	const entt::entity spark = rig::makeStar(*ecs, 36.f, 0.f, 28.f, 12.f, 5, -90.f,
											 rig::fill(0.96f, 0.86f, 0.32f), "spark");
	rig::parentTo(*ecs, plate, starter);
	rig::parentTo(*ecs, sun, starter);
	rig::parentTo(*ecs, spark, starter);

	auto workspaceRoot = [colibri]() {
		return colibri->prefs().workspace.empty() ? AppPaths::getUserDataDir()
												  : colibri->prefs().workspace;
	};

	if (auto* win = colibri->window()) {
		win->chat().setSystemPrompt(rigWorksSystemPrompt());
		registerRigWorksTools(win->chat(), project, workspaceRoot);
		win->chat().appendLine(
			rigkit::LlmTranscriptLine::Kind::System,
			"RigWorks tools ready. Try: \"Create a small house using rectangles and a triangle "
			"roof\", \"Build a solar system group with a sun and 3 planets\", or \"Export the "
			"scene as a .rig document\".");
	}
	if (llm) {
		llm->chat().setSystemPrompt(rigWorksSystemPrompt());
		registerRigWorksTools(llm->chat(), project, workspaceRoot);
	}

	if (auto* mui = rigkit::rigImGui::mui(m_engine)) {
		mui->setFirstRunHostDockLayout({"Colibri"});
	}

	if (m_smoke) {
		m_failed = !runRigWorksToolsSmoke(*ecs, *project);
		if (auto* win = m_engine->getWindow()) {
			glfwSetWindowShouldClose(win, GLFW_TRUE);
		}
	}
}
