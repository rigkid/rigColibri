#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "core/json.h"

namespace rigkit {

class MEcs;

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

struct ColibriTranscriptLine {
	enum class Kind { System, User, Assistant, Thought, Tool, Error };
	Kind kind = Kind::System;
	std::string text;
};

struct ColibriToolDef {
	std::string name;
	json parameters; ///< JSON Schema object for the tool parameters.
	std::string description;
	bool needsConfirm = false;
	std::function<std::string(MEcs&, const json& args, std::string& err)> fn;
};

struct ColibriPendingWrite {
	std::string toolCallId;
	std::string name;
	json args;
	std::string summary;
};

/**
 * @brief Chat + OpenAI tool loop state for the Colibri panel.
 * @details HTTP runs on a worker; tool bodies run on the main thread via pollTools().
 */
class ColibriChat {
  public:
	void setPort(std::uint16_t port);
	void setModelId(std::string id);
	const std::string& modelId() const { return m_modelId; }
	void setWorkspace(std::string root);
	/** @brief Cap chat completion length (coli otherwise asks for the whole context). */
	void setMaxTokens(int n);

	void addTool(ColibriToolDef tool);
	void clearTools() { m_tools.clear(); }

	bool busy() const;
	ColibriPhase phase() const;
	void setPhase(ColibriPhase phase);
	std::string statusText() const;
	void setStatusText(std::string text);

	std::vector<ColibriTranscriptLine> transcriptSnapshot() const;
	void appendLine(ColibriTranscriptLine::Kind kind, const std::string& text);

	/** @brief Send a user message (spawns worker). */
	bool sendUser(const std::string& text);

	/** @brief Main-thread: run ready tool calls / apply Allow or Deny. */
	void pollTools(MEcs* ecs);

	bool hasPendingWrite() const;
	ColibriPendingWrite pendingWrite() const;
	void answerPendingWrite(bool allow);

	void cancel();

  private:
	void workerTurn();
	/** @brief Append @p delta onto the last transcript line of @p kind (creates one if needed). */
	void appendStreaming(ColibriTranscriptLine::Kind kind, const std::string& delta);
	json toolsArray() const;
	bool pathAllowed(const std::string& absPath) const;
	std::string runToolOnMain(MEcs& ecs, const std::string& name, const json& args,
							  std::string& err);

	mutable std::mutex m_mu;
	std::vector<ColibriToolDef> m_tools;
	std::vector<ColibriTranscriptLine> m_lines;
	json m_messages = json::array();
	std::uint16_t m_port = 0;
	int m_maxTokens = 512;
	std::string m_modelId;
	std::string m_workspace;
	ColibriPhase m_phase = ColibriPhase::NoRuntime;
	std::string m_status;
	bool m_busy = false;
	bool m_cancel = false;
	int m_rounds = 0;

	struct PendingTool {
		std::string id;
		std::string name;
		json args;
	};
	std::vector<PendingTool> m_toolsReady; ///< Filled by worker; drained on main.
	ColibriPendingWrite m_pendingWrite;
	bool m_havePendingWrite = false;
	bool m_writeAnswered = false;
	bool m_writeAllow = false;
	json m_pendingAssistant; ///< Assistant message with tool_calls waiting for results.
};

} // namespace rigkit
