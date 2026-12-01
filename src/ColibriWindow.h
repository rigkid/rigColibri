#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "ColibriChat.h"
#include "ColibriRuntime.h"
#include "ImGuiPanel.h"

namespace rigkit {

/**
 * @brief Dockable Colibri panel - install model, chat, confirm writes.
 */
class ColibriWindow : public ImGuiPanel {
  public:
	explicit ColibriWindow(const std::string& title = "Colibri");

	void renderContents() override;
	void renderFooter() override;
	float footerHeight() const override;

	/** @brief Drain runtime / tool work - call from Update. */
	void tick();

	ColibriChat& chat() { return m_chat; }
	ColibriRuntime& runtime() { return m_runtime; }

	void setWorkspace(const std::string& workspace);
	void setFixedPort(int port);
	void setGenLimits(int maxTokens, int contextTokens);
	void setGpuDevices(const std::string& devices);
	void setBackend(const std::string& backend);

  private:
	void refreshPhase();
	void drawInstall();
	void drawReadyModelBar();
	void drawTranscript();
	void drawComposer();
	void refreshInstalled();
	void beginListCatalog();
	void beginDownload(const std::string& modelId);
	void cancelDownload();
	void beginServeInstalled(const ColibriModelInfo& model);
	void beginServe();
	void waitUntilHealthy();
	void cancelStart();
	/** @brief Stop serve and show the installed / catalog picker. */
	void openModelPicker(bool showCatalog);
	std::uint16_t claimPort() const;

	ColibriRuntime m_runtime;
	ColibriChat m_chat;
	std::vector<ColibriModelInfo> m_installed;
	std::vector<ColibriModelInfo> m_catalog;
	bool m_showCatalog = false;
	bool m_showUnfitCatalog = false;
	std::string m_workspace;
	int m_fixedPort = 0;
	int m_maxTokens = 512;
	int m_contextTokens = 4096;
	std::string m_input;
	bool m_scrollToBottom = true;
	std::string m_downloadModel;
	float m_statusPollAccum = 0.f;
	float m_startElapsed = 0.f;
	std::atomic<bool> m_startCancel{false};
	std::atomic<std::uint64_t> m_downloadEpoch{0};
	std::atomic<bool> m_pollBusy{false};
	std::atomic<double> m_downloadDone{0.0};
	std::atomic<double> m_downloadTotal{0.0};

	mutable std::mutex m_listMu;
	std::vector<ColibriModelInfo> m_pendingInstalled;
	std::vector<ColibriModelInfo> m_pendingCatalog;
	bool m_havePendingInstalled = false;
	bool m_havePendingCatalog = false;
	std::string m_installPhase; ///< Guarded by m_listMu (worker write, UI read).
};

} // namespace rigkit
