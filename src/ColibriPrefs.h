#pragma once

#include <string>
#include <vector>
#include "ecs/PropertyReflection.h"

namespace rigkit {

/**
 * @brief Preferences for **rigColibri** (File > Preferences).
 * @details No API key and no cloud provider list - the pack talks only to a
 *          local coli serve. Models live in a shared folder so every RigKit
 *          app on this machine reuses the same downloads.
 */
struct ColibriPrefs {
	std::string workspace;	  ///< Tool jail root; empty = AppPaths::getUserDataDir().
	std::string modelsDir;	  ///< Empty = ColibriPaths::defaultModelsDir() (shared).
	int fixedPort = 0;		  ///< 0 = claim a free loopback port each start.
	int maxTokens = 512;	  ///< Cap completion length (coli defaults to full context).
	int contextTokens = 4096; ///< Engine CTX; lower frees VRAM for expert cache.
	/**
	 * @brief Coli `--gpu` device list written into setup.json before start.
	 * @details Empty = leave coli's default (`auto` on CUDA setups). `none` forces
	 *          CPU. One index (`0`) or two (`0,1`) for Vulkan dual-device / CUDA
	 *          multi-GPU. CUDA may take more than two. Restart the model after change.
	 */
	std::string gpuDevices;
	/**
	 * @brief Coli setup `--backend` (empty = auto; on arm64 the runtime forces cpu).
	 * @details Values: empty/auto, cpu, vulkan, cuda.
	 */
	std::string backend;

	std::vector<sProp> GetProperties() {
		return {
			{0, "Workspace", EPT_STRING, &workspace},
			{1, "Models Dir", EPT_STRING, &modelsDir},
			{2, "Fixed Port", EPT_INT, &fixedPort},
			{3, "Max Tokens", EPT_INT, &maxTokens},
			{4, "Context Tokens", EPT_INT, &contextTokens},
			{5, "GPU Devices", EPT_STRING, &gpuDevices},
			{6, "Backend", EPT_STRING, &backend},
		};
	}
};

} // namespace rigkit
