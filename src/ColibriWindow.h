#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "ColibriBackend.h"
#include "ImGuiPanel.h"
#include "LlmChat.h"

namespace rigkit {

/** @brief Where the Colibri panel is in install / serve / chat. */
enum class ColibriPhase {
	NoRuntime,
	NoModel,
	ListingModels,
	ChoosingModel,
	Downloading,
	Starting,
	Ready,
	Error,
};

/**
 * @brief Dockable Colibri panel - install model, chat, confirm writes.
 * @details Install, catalog and download stay here; serving a model is the **ColibriBackend**
 * (also registered on **rigLlm**), and the chat is an **LlmChat** pointed at that backend.
 */
class ColibriWindow : public ImGuiPanel {
  public:
	explicit ColibriWindow(const std::string& title = "Colibri");

	/** @brief Attach the backend this panel installs for and chats with. Call once, after creation.
	 */
	void bind(std::shared_ptr<ColibriBackend> backend);

	void renderContents() override;
	void renderFooter() override;
	float footerHeight() const override;

	/** @brief Drain download / start progress and tool work - call from Update. */
	void tick();

	LlmChat& chat() { return m_chat; }
	ColibriRuntime& runtime() { return m_backend->runtime(); }

	void setWorkspace(const std::string& workspace);
	void setGenLimits(int maxTokens, int contextTokens);
	void setGpuDevices(const std::string& devices);
	void setBackend(const std::string& backend);

  private:
	ColibriPhase colibriPhase() const;
	void setColibriPhase(ColibriPhase phase);
	std::string colibriStatus() const;
	void setColibriStatus(std::string text);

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
	void cancelStart();
	/** @brief Stop serve and show the installed / catalog picker. */
	void openModelPicker(bool showCatalog);

	std::shared_ptr<ColibriBackend> m_backend;
	LlmChat m_chat;
	std::vector<ColibriModelInfo> m_installed;
	std::vector<ColibriModelInfo> m_catalog;
	bool m_showCatalog = false;
	bool m_showUnfitCatalog = false;
	std::string m_workspace;
	int m_maxTokens = 512;
	int m_contextTokens = 4096;
	std::string m_input;
	bool m_scrollToBottom = true;
	std::string m_downloadModel;
	float m_statusPollAccum = 0.f;
	float m_startElapsed = 0.f;
	std::atomic<std::uint64_t> m_downloadEpoch{0};
	std::atomic<bool> m_pollBusy{false};
	std::atomic<double> m_downloadDone{0.0};
	std::atomic<double> m_downloadTotal{0.0};

	mutable std::mutex m_stateMu;
	ColibriPhase m_phase = ColibriPhase::NoRuntime; ///< Guarded by m_stateMu (workers write).
	std::string m_status;							///< Guarded by m_stateMu.

	mutable std::mutex m_listMu;
	std::vector<ColibriModelInfo> m_pendingInstalled;
	std::vector<ColibriModelInfo> m_pendingCatalog;
	bool m_havePendingInstalled = false;
	bool m_havePendingCatalog = false;
	std::string m_installPhase; ///< Guarded by m_listMu (worker write, UI read).
};

} // namespace rigkit
