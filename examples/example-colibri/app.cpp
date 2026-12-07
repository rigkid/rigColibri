#include "app.h"

#include "core/RigKitEngine.h"
#include "core/pack/MPack.h"
#include "core/util/AppPaths.h"
#include "ecs/MEcs.h"
#include "packs/rigAcp/src/rigAcp.h"
#include "packs/rigColibri/src/rigColibri.h"
#include "packs/rigComponent/src/rigComponent.h"
#include "packs/rigImGui/src/rigImGui.h"
#include "packs/rigLlm/src/rigLlm.h"
#include "packs/rigLlmComponent/src/rigLlmComponent.h"
#include "packs/rigSystems/src/rigSystems.h"
#include "CAssetRef.h"
#include "CCode.h"

#include <filesystem>
#include <fstream>
#include <spdlog/spdlog.h>
#include <string>

namespace {

constexpr const char* kSample = R"(# example-colibri sample
# Ask Colibri to read this file, then write a short note next to it.

def hello():
	print("hello from the workspace")
)";

std::string writeSampleFile() {
	namespace fs = std::filesystem;
	const fs::path path = fs::path(AppPaths::getUserDataDir()) / "sample.py";
	std::error_code ec;
	fs::create_directories(path.parent_path(), ec);
	std::ofstream f(path, std::ios::binary | std::ios::trunc);
	if (f) {
		f.write(kSample, static_cast<std::streamsize>(std::char_traits<char>::length(kSample)));
	}
	return path.string();
}

} // namespace

void ColibriExampleApp::setup() {
	spdlog::info("example-colibri - local model chat");
	m_engine->setClearColor(0.10f, 0.11f, 0.14f, 1.0f);

	auto* packs = m_engine->getPackManager();
	if (!packs) {
		return;
	}
	packs->registerPack<rigkit::rigComponent>();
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

	const std::string samplePath = writeSampleFile();
	if (auto* ecs = m_engine->getECSManager()) {
		rigkit::ecs::CCode code;
		code.name = "sample.py";
		code.text = kSample;
		code.language = "python";
		code.dirty = false;
		code.epoch = 1;
		const auto entity = ecs->createEntity("sample.py");
		ecs->addComponent(entity, code);
		rigkit::ecs::CAssetRef asset;
		asset.kind = rigkit::ecs::CAssetRef::Kind::Other;
		asset.path = samplePath;
		ecs->addComponent(entity, asset);
	}

	spdlog::info("example-colibri workspace sample: {}", samplePath);
}
