#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "core/json.h"
#include "ProcessStdio.h"

namespace rigkit {

/** @brief Catalog row (`coli setup --list`) or a folder already on disk. */
struct ColibriModelInfo {
	std::string id;
	std::string name;
	std::string path; ///< Absolute model dir when already installed; empty for catalog-only.
	double downloadGb = 0.0;
	std::string status;
	bool fits = false;
	bool recommended = false;
	bool installed = false;
	std::string reason;
	std::string estimateWhere;
	double estimateTokS = 0.0;
};

/**
 * @brief Spawn coli under the sandbox (COLI_SETUP_HOME + cwd = runtime).
 * @details One-shot CLI capture for list/status/setup; long-lived serve child.
 *          All coli spawn paths take one mutex - cancel + start must not race.
 */
class ColibriRuntime {
  public:
	ColibriRuntime() = default;
	~ColibriRuntime();

	ColibriRuntime(const ColibriRuntime&) = delete;
	ColibriRuntime& operator=(const ColibriRuntime&) = delete;

	std::string lastError() const;
	std::uint16_t port() const;
	std::string modelId() const;
	bool serveRunning() const;
	bool downloadRunning() const;

	/** @brief Resolve python + coli script; false when either is missing. */
	bool prepare();

	/** @brief Folders under modelsDir() that look like complete models. */
	bool listInstalledModels(std::vector<ColibriModelInfo>& out);

	/** @brief `coli setup --list --json` -> catalog rows. */
	bool listCatalogModels(std::vector<ColibriModelInfo>& out);

	/**
	 * @brief Engine context length for the next setup/select (frees VRAM for experts).
	 * @details Passed as coli setup --ctx. 0 leaves coli's automatic (often huge).
	 */
	void setContextTokens(int n);

	/**
	 * @brief Coli `--gpu` value patched into setup.json before start (empty = no patch).
	 * @details `none`, `auto`, or a device list (`0` / `0,1`). Vulkan accepts at most two.
	 */
	void setGpuDevices(std::string devices);

	/**
	 * @brief Coli setup `--backend` (empty/auto; arm64 always forces cpu at spawn).
	 */
	void setBackend(std::string backend);

	/** @brief Point setup.json at an on-disk model (no download, no start). */
	bool selectInstalledModel(const std::string& modelDir, std::uint16_t port);

	/** @brief Start `coli setup --yes --model ... --no-start` (detached). */
	bool startModelDownload(const std::string& modelId, std::uint16_t port);

	/** @brief Kill the setup child (Cancel during download). */
	void cancelModelDownload();

	/** @brief Poll `coli status --json` into @p out. */
	bool statusJson(json& out);

	/**
	 * @brief `coli start --background --no-browser --no-ui --json`.
	 * @details Port comes from setup.json (written by coli setup), not argv.
	 */
	bool startServe();

	/** @brief Stop serve child (and ask coli stop). */
	void stopServe();

	enum class Health : std::uint8_t { Down, Loading, Ok };

	/**
	 * @brief Probe loopback /health.
	 * @param detail Filled with a short human line (port, state, error).
	 */
	Health probeHealth(std::string& detail) const;

	/** @brief True when /health answers 200 on the serve port. */
	bool healthOk() const;

  private:
	bool prepareUnlocked();
	bool runCaptureUnlocked(const std::vector<std::string>& coliArgs, std::string& stdoutText,
							int timeoutMs = 120000);
	std::vector<std::pair<std::string, std::string>> baseEnv() const;
	std::vector<std::string> pythonPrefix() const;
	void stopServeUnlocked();
	/** @brief Append setup --backend / --no-gpu from prefs + arm64 floor. */
	void appendSetupBackendFlags(std::vector<std::string>& args) const;
	/**
	 * @brief Rewrite COLI_SETUP_HOME/setup.json `--gpu` + Vulkan/CUDA env from prefs.
	 * @details coli start only reads setup.json; global --gpu is not on the start subcommand.
	 */
	bool applyGpuToSetupConfigUnlocked();

	mutable std::mutex m_mu;
	ProcessStdio m_serve;
	ProcessStdio m_setup;
	std::string m_python;
	std::string m_coli;
	std::string m_lastError;
	std::string m_modelId;
	std::uint16_t m_port = 0;
	int m_contextTokens = 4096;
	std::string m_gpuDevices;
	std::string m_backend;
};

} // namespace rigkit
