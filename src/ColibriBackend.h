#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ColibriRuntime.h"
#include "ILlmBackend.h"

namespace rigkit {

/**
 * @brief Colibri (`coli serve`) as a **rigLlm** backend.
 * @details Owns the `ColibriRuntime` sandbox. start(model) selects an installed model (path or
 * id; empty = keep the model already in `setup.json`), spawns `coli`, and a worker waits for
 * `/health` and reads the engine's own `coli status` for the backend and GPU it really uses.
 * Installing models and the catalog stay with the Colibri window and runtime. stop() kills the
 * serve child. Not a model downloader and not a chat: pair it with **LlmChat**.
 */
class ColibriBackend : public ILlmBackend {
  public:
	ColibriBackend() = default;
	~ColibriBackend() override;

	ColibriRuntime& runtime() { return m_runtime; }

	/** @brief Fixed loopback port for the engine; 0 = a free port per start. */
	void setFixedPort(int port) { m_fixedPort = port; }
	/** @brief Port for the next start or download (fixed pref, else a free one; 0 on failure). */
	std::uint16_t claimPort() const;

	/** @brief List installed models into @p out and remember their ids for modelChoices(). */
	void rescan(std::vector<ColibriModelInfo>& out);

	std::string id() const override { return "colibri"; }
	LlmBackendStatus status() const override;
	std::vector<std::string> modelChoices() const override;
	bool start(const std::string& model) override;
	void stop() override;
	bool endpoint(LlmEndpoint& out) const override;

  private:
	void startWorker(std::string model, std::uint16_t port);
	void waitUntilHealthy();
	void fail(const std::string& why);
	void setDetail(const std::string& detail);
	void joinWorker();

	ColibriRuntime m_runtime;
	std::atomic<int> m_fixedPort{0};

	mutable std::mutex m_mu;
	std::vector<std::string> m_installed; ///< Guarded by m_mu.
	bool m_pending = false;
	bool m_ready = false;
	std::uint16_t m_port = 0;
	std::string m_modelId;
	std::string m_actualBackend;
	std::string m_actualDevice;
	std::string m_detail;

	std::thread m_worker;
	std::atomic<bool> m_cancel{false};
};

} // namespace rigkit
