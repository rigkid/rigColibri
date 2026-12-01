#include "ColibriChat.h"

#include "CodeBridge.h"
#include "ColibriHttp.h"
#include "ecs/MEcs.h"

#include <functional>
#include <map>
#include <thread>

namespace rigkit {
namespace {

constexpr int kMaxRounds = 8;
constexpr size_t kMaxToolResultChars = 200000;

std::string clip(std::string s, size_t maxChars) {
	if (s.size() <= maxChars) {
		return s;
	}
	s.resize(maxChars);
	s += "\n...[truncated]";
	return s;
}

std::string deltaTextField(const json& delta, const char* key) {
	if (!delta.contains(key)) {
		return {};
	}
	const auto& v = delta[key];
	if (v.is_string()) {
		return v.get<std::string>();
	}
	return {};
}

/** @brief Pull any known "thinking" / reasoning field from a stream delta or message. */
std::string extractThought(const json& obj) {
	for (const char* key : {"reasoning_content", "reasoning", "thinking", "thought"}) {
		const std::string t = deltaTextField(obj, key);
		if (!t.empty()) {
			return t;
		}
	}
	return {};
}

struct StreamToolAcc {
	std::string id;
	std::string name;
	std::string arguments;
};

struct StreamResult {
	std::string content;
	std::string thought;
	std::string finishReason;
	std::map<int, StreamToolAcc> toolCalls;
	std::string parseError;
	bool done = false;
};

void applyStreamDelta(StreamResult& acc, const json& chunk) {
	if (!chunk.contains("choices") || !chunk["choices"].is_array() || chunk["choices"].empty()) {
		return;
	}
	const json& choice = chunk["choices"][0];
	if (choice.contains("finish_reason") && choice["finish_reason"].is_string()) {
		acc.finishReason = choice["finish_reason"].get<std::string>();
	}

	json delta = json::object();
	if (choice.contains("delta") && choice["delta"].is_object()) {
		delta = choice["delta"];
	} else if (choice.contains("message") && choice["message"].is_object()) {
		// Non-stream shaped payload slipped through - treat message as a full delta.
		delta = choice["message"];
	}

	const std::string content = deltaTextField(delta, "content");
	if (!content.empty()) {
		acc.content += content;
	}
	const std::string thought = extractThought(delta);
	if (!thought.empty()) {
		acc.thought += thought;
	}

	if (delta.contains("tool_calls") && delta["tool_calls"].is_array()) {
		for (const auto& tc : delta["tool_calls"]) {
			const int index = tc.value("index", 0);
			StreamToolAcc& slot = acc.toolCalls[index];
			if (tc.contains("id") && tc["id"].is_string()) {
				const std::string id = tc["id"].get<std::string>();
				if (!id.empty()) {
					slot.id = id;
				}
			}
			if (tc.contains("function") && tc["function"].is_object()) {
				const auto& fn = tc["function"];
				if (fn.contains("name") && fn["name"].is_string()) {
					const std::string name = fn["name"].get<std::string>();
					if (!name.empty()) {
						slot.name = name;
					}
				}
				if (fn.contains("arguments") && fn["arguments"].is_string()) {
					slot.arguments += fn["arguments"].get<std::string>();
				}
			}
		}
	}
}

void feedSseChunk(StreamResult& acc, std::string& lineBuf, const char* data, size_t len,
				  const std::function<void(const StreamResult&, const std::string& contentDelta,
										   const std::string& thoughtDelta)>& onDelta) {
	lineBuf.append(data, len);
	for (;;) {
		const auto nl = lineBuf.find('\n');
		if (nl == std::string::npos) {
			break;
		}
		std::string line = lineBuf.substr(0, nl);
		lineBuf.erase(0, nl + 1);
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.empty()) {
			continue;
		}
		if (line.rfind("data:", 0) != 0) {
			continue;
		}
		std::string payload = line.substr(5);
		while (!payload.empty() && (payload.front() == ' ' || payload.front() == '\t')) {
			payload.erase(payload.begin());
		}
		if (payload == "[DONE]") {
			acc.done = true;
			continue;
		}
		json chunk;
		try {
			chunk = json::parse(payload);
		} catch (const std::exception& e) {
			acc.parseError = e.what();
			continue;
		}
		const size_t contentBefore = acc.content.size();
		const size_t thoughtBefore = acc.thought.size();
		applyStreamDelta(acc, chunk);
		const std::string contentDelta =
			acc.content.size() > contentBefore ? acc.content.substr(contentBefore) : std::string{};
		const std::string thoughtDelta =
			acc.thought.size() > thoughtBefore ? acc.thought.substr(thoughtBefore) : std::string{};
		if (onDelta) {
			onDelta(acc, contentDelta, thoughtDelta);
		}
	}
}

} // namespace

void ColibriChat::setPort(std::uint16_t port) {
	std::lock_guard lock(m_mu);
	m_port = port;
}

void ColibriChat::setModelId(std::string id) {
	std::lock_guard lock(m_mu);
	m_modelId = std::move(id);
}

void ColibriChat::setWorkspace(std::string root) {
	std::lock_guard lock(m_mu);
	m_workspace = std::move(root);
}

void ColibriChat::setMaxTokens(int n) {
	std::lock_guard lock(m_mu);
	m_maxTokens = n > 0 ? n : 512;
}

void ColibriChat::addTool(ColibriToolDef tool) {
	std::lock_guard lock(m_mu);
	m_tools.push_back(std::move(tool));
}

bool ColibriChat::busy() const {
	std::lock_guard lock(m_mu);
	return m_busy;
}

ColibriPhase ColibriChat::phase() const {
	std::lock_guard lock(m_mu);
	return m_phase;
}

void ColibriChat::setPhase(ColibriPhase phase) {
	std::lock_guard lock(m_mu);
	m_phase = phase;
}

std::string ColibriChat::statusText() const {
	std::lock_guard lock(m_mu);
	return m_status;
}

void ColibriChat::setStatusText(std::string text) {
	std::lock_guard lock(m_mu);
	m_status = std::move(text);
}

std::vector<ColibriTranscriptLine> ColibriChat::transcriptSnapshot() const {
	std::lock_guard lock(m_mu);
	return m_lines;
}

void ColibriChat::appendLine(ColibriTranscriptLine::Kind kind, const std::string& text) {
	std::lock_guard lock(m_mu);
	m_lines.push_back({kind, text});
}

void ColibriChat::appendStreaming(ColibriTranscriptLine::Kind kind, const std::string& delta) {
	if (delta.empty()) {
		return;
	}
	std::lock_guard lock(m_mu);
	if (m_lines.empty() || m_lines.back().kind != kind) {
		m_lines.push_back({kind, delta});
	} else {
		m_lines.back().text += delta;
	}
}

bool ColibriChat::pathAllowed(const std::string& absPath) const {
	if (m_workspace.empty()) {
		return false;
	}
	const std::string root = CodeBridge::normalizePath(m_workspace);
	const std::string path = CodeBridge::normalizePath(absPath);
	if (path == root) {
		return true;
	}
#if defined(_WIN32)
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	if (path.size() <= root.size()) {
		return false;
	}
	if (path.compare(0, root.size(), root) != 0) {
		return false;
	}
	return path[root.size()] == sep;
}

json ColibriChat::toolsArray() const {
	json arr = json::array();
	for (const auto& t : m_tools) {
		arr.push_back({{"type", "function"},
					   {"function",
						{{"name", t.name},
						 {"description", t.description},
						 {"parameters", t.parameters.is_null() ? json::object() : t.parameters}}}});
	}
	return arr;
}

bool ColibriChat::sendUser(const std::string& text) {
	{
		std::lock_guard lock(m_mu);
		if (m_busy || m_phase != ColibriPhase::Ready || text.empty() || m_port == 0) {
			return false;
		}
		m_busy = true;
		m_cancel = false;
		m_rounds = 0;
		m_messages.push_back({{"role", "user"}, {"content", text}});
		m_lines.push_back({ColibriTranscriptLine::Kind::User, text});
		m_status = "Thinking...";
	}
	std::thread([this]() { workerTurn(); }).detach();
	return true;
}

void ColibriChat::cancel() {
	std::lock_guard lock(m_mu);
	m_cancel = true;
}

bool ColibriChat::hasPendingWrite() const {
	std::lock_guard lock(m_mu);
	return m_havePendingWrite;
}

ColibriPendingWrite ColibriChat::pendingWrite() const {
	std::lock_guard lock(m_mu);
	return m_pendingWrite;
}

void ColibriChat::answerPendingWrite(bool allow) {
	std::lock_guard lock(m_mu);
	if (!m_havePendingWrite) {
		return;
	}
	m_writeAllow = allow;
	m_writeAnswered = true;
}

std::string ColibriChat::runToolOnMain(MEcs& ecs, const std::string& name, const json& args,
									   std::string& err) {
	ColibriToolDef* def = nullptr;
	{
		std::lock_guard lock(m_mu);
		for (auto& t : m_tools) {
			if (t.name == name) {
				def = &t;
				break;
			}
		}
	}
	if (!def || !def->fn) {
		err = "unknown tool: " + name;
		return {};
	}
	return def->fn(ecs, args, err);
}

void ColibriChat::pollTools(MEcs* ecs) {
	if (!ecs) {
		return;
	}

	PendingTool answeredCall;
	bool finishWrite = false;
	bool allowWrite = false;
	{
		std::lock_guard lock(m_mu);
		if (m_havePendingWrite && m_writeAnswered) {
			answeredCall.id = m_pendingWrite.toolCallId;
			answeredCall.name = m_pendingWrite.name;
			answeredCall.args = m_pendingWrite.args;
			allowWrite = m_writeAllow;
			m_havePendingWrite = false;
			m_writeAnswered = false;
			// Drop the head pending tool (the one we are answering).
			if (!m_toolsReady.empty() && m_toolsReady.front().id == answeredCall.id) {
				m_toolsReady.erase(m_toolsReady.begin());
			}
			finishWrite = true;
		} else if (m_havePendingWrite) {
			return;
		}
	}
	if (finishWrite) {
		json toolResults = json::array();
		if (!allowWrite) {
			appendLine(ColibriTranscriptLine::Kind::Tool, "Denied " + answeredCall.name);
			toolResults.push_back({{"role", "tool"},
								   {"tool_call_id", answeredCall.id},
								   {"content", "denied by user"}});
		} else {
			std::string err;
			std::string result =
				runToolOnMain(*ecs, answeredCall.name, answeredCall.args, err);
			if (!err.empty()) {
				appendLine(ColibriTranscriptLine::Kind::Error, err);
				toolResults.push_back({{"role", "tool"},
									   {"tool_call_id", answeredCall.id},
									   {"content", err}});
			} else {
				appendLine(ColibriTranscriptLine::Kind::Tool, "Wrote via " + answeredCall.name);
				toolResults.push_back({{"role", "tool"},
									   {"tool_call_id", answeredCall.id},
									   {"content", clip(result, kMaxToolResultChars)}});
			}
		}
		{
			std::lock_guard lock(m_mu);
			if (!m_pendingAssistant.is_null()) {
				m_messages.push_back(m_pendingAssistant);
				m_pendingAssistant = nullptr;
			}
			for (auto& tr : toolResults) {
				m_messages.push_back(tr);
			}
			m_status = "Thinking...";
		}
		std::thread([this]() { workerTurn(); }).detach();
		return;
	}

	std::vector<PendingTool> ready;
	{
		std::lock_guard lock(m_mu);
		ready.swap(m_toolsReady);
	}
	if (ready.empty()) {
		return;
	}

	json toolResults = json::array();
	size_t index = 0;
	for (; index < ready.size(); ++index) {
		const auto& call = ready[index];
		bool needsConfirm = false;
		{
			std::lock_guard lock(m_mu);
			for (const auto& t : m_tools) {
				if (t.name == call.name) {
					needsConfirm = t.needsConfirm;
					break;
				}
			}
		}
		if (needsConfirm) {
			std::lock_guard lock(m_mu);
			m_pendingWrite.toolCallId = call.id;
			m_pendingWrite.name = call.name;
			m_pendingWrite.args = call.args;
			m_pendingWrite.summary =
				call.name + " " + call.args.value("path", std::string("(no path)"));
			m_havePendingWrite = true;
			m_writeAnswered = false;
			m_status = "Allow write?";
			// Put remaining calls (including this one) back - this one waits for answer.
			m_toolsReady.clear();
			for (size_t j = index; j < ready.size(); ++j) {
				m_toolsReady.push_back(ready[j]);
			}
			return;
		}

		std::string err;
		std::string result = runToolOnMain(*ecs, call.name, call.args, err);
		appendLine(ColibriTranscriptLine::Kind::Tool, "Tool: " + call.name);
		if (!err.empty()) {
			toolResults.push_back({{"role", "tool"}, {"tool_call_id", call.id}, {"content", err}});
		} else {
			toolResults.push_back({{"role", "tool"},
								   {"tool_call_id", call.id},
								   {"content", clip(result, kMaxToolResultChars)}});
		}
	}

	{
		std::lock_guard lock(m_mu);
		if (!m_pendingAssistant.is_null()) {
			m_messages.push_back(m_pendingAssistant);
			m_pendingAssistant = nullptr;
		}
		for (auto& tr : toolResults) {
			m_messages.push_back(tr);
		}
		m_status = "Thinking...";
	}
	std::thread([this]() { workerTurn(); }).detach();
}

void ColibriChat::workerTurn() {
	json messages;
	json tools;
	std::uint16_t port = 0;
	std::string model;
	int maxTokens = 512;
	{
		std::lock_guard lock(m_mu);
		messages = m_messages;
		tools = toolsArray();
		port = m_port;
		model = m_modelId;
		maxTokens = m_maxTokens > 0 ? m_maxTokens : 512;
		if (m_cancel) {
			m_busy = false;
			m_status = "Cancelled";
			return;
		}
		if (m_rounds >= kMaxRounds) {
			m_busy = false;
			m_status = "Stopped after tool round limit";
			m_lines.push_back({ColibriTranscriptLine::Kind::System, m_status});
			return;
		}
		++m_rounds;
		m_status = "Thinking...";
	}

	auto buildBody = [&](bool withTools, bool stream) -> std::string {
		json body = {{"model", model.empty() ? "colibri" : model},
					 {"messages", messages},
					 {"max_tokens", maxTokens},
					 {"stream", stream}};
		if (withTools && !tools.empty()) {
			body["tools"] = tools;
		}
		return body.dump();
	};

	auto makeReq = [&](const std::string& body) {
		ColibriHttpRequest req;
		req.host = "127.0.0.1";
		req.port = port;
		req.method = "POST";
		req.path = "/v1/chat/completions";
		req.body = body;
		req.timeoutMs = 600000;
		return req;
	};

	auto finishWithTools = [&](const std::string& content, const std::map<int, StreamToolAcc>& calls) {
		json msg = {{"role", "assistant"}, {"content", content}};
		json toolCalls = json::array();
		std::vector<PendingTool> pending;
		for (const auto& [index, slot] : calls) {
			(void)index;
			json tc = {{"id", slot.id.empty() ? ("call_" + std::to_string(pending.size())) : slot.id},
					   {"type", "function"},
					   {"function",
						{{"name", slot.name},
						 {"arguments", slot.arguments.empty() ? "{}" : slot.arguments}}}};
			toolCalls.push_back(tc);
			PendingTool p;
			p.id = tc["id"].get<std::string>();
			p.name = slot.name;
			try {
				p.args = json::parse(slot.arguments.empty() ? "{}" : slot.arguments);
			} catch (...) {
				p.args = json::object();
			}
			pending.push_back(std::move(p));
		}
		msg["tool_calls"] = toolCalls;
		std::lock_guard lock(m_mu);
		m_pendingAssistant = msg;
		m_toolsReady = std::move(pending);
		m_status = "Running tools...";
	};

	auto finishText = [&](const std::string& content) {
		std::lock_guard lock(m_mu);
		m_messages.push_back({{"role", "assistant"}, {"content", content}});
		m_busy = false;
		m_status = "Ready";
	};

	auto fail = [&](const std::string& err) {
		appendLine(ColibriTranscriptLine::Kind::Error, err);
		std::lock_guard lock(m_mu);
		m_busy = false;
		m_status = err;
	};

	auto runStream = [&](bool withTools) -> StreamResult {
		StreamResult acc;
		std::string lineBuf;
		ColibriHttpResponse res = colibriHttpStream(
			makeReq(buildBody(withTools, true)),
			[&](const char* data, size_t len) -> bool {
				{
					std::lock_guard lock(m_mu);
					if (m_cancel) {
						return false;
					}
				}
				feedSseChunk(acc, lineBuf, data, len,
							 [&](const StreamResult& cur, const std::string& contentDelta,
								 const std::string& thoughtDelta) {
								 if (!thoughtDelta.empty()) {
									 appendStreaming(ColibriTranscriptLine::Kind::Thought,
													 thoughtDelta);
									 std::lock_guard lock(m_mu);
									 m_status = "Thinking...";
								 }
								 if (!contentDelta.empty()) {
									 appendStreaming(ColibriTranscriptLine::Kind::Assistant,
													 contentDelta);
									 std::lock_guard lock(m_mu);
									 m_status = "Writing... (" + std::to_string(cur.content.size()) +
												" chars)";
								 }
								 if (!cur.toolCalls.empty() && contentDelta.empty() &&
									 thoughtDelta.empty()) {
									 std::lock_guard lock(m_mu);
									 m_status = "Planning tools...";
								 }
							 });
				return true;
			});

		if (!res.error.empty() && res.error != "aborted") {
			acc.parseError = res.error;
			return acc;
		}
		{
			std::lock_guard lock(m_mu);
			if (m_cancel || res.error == "aborted") {
				acc.parseError = "Cancelled";
				return acc;
			}
		}
		if (res.status < 200 || res.status >= 300) {
			// Non-SSE error body - keep it for retry / display.
			acc.parseError = "HTTP " + std::to_string(res.status) + ": " + clip(res.body, 400);
			acc.finishReason = "http_error";
			return acc;
		}
		// Some servers ignore stream and return a full JSON object.
		if (acc.content.empty() && acc.toolCalls.empty() && !res.body.empty() &&
			res.body.find("data:") == std::string::npos) {
			try {
				json root = json::parse(res.body);
				applyStreamDelta(acc, root);
				if (acc.content.empty() && root.contains("choices") && root["choices"].is_array() &&
					!root["choices"].empty()) {
					const json& msg = root["choices"][0].value("message", json::object());
					acc.content = msg.value("content", "");
					const std::string thought = extractThought(msg);
					if (!thought.empty()) {
						acc.thought = thought;
					}
					if (msg.contains("tool_calls") && msg["tool_calls"].is_array()) {
						int i = 0;
						for (const auto& tc : msg["tool_calls"]) {
							StreamToolAcc slot;
							slot.id = tc.value("id", "");
							if (tc.contains("function") && tc["function"].is_object()) {
								slot.name = tc["function"].value("name", "");
								slot.arguments = tc["function"].value("arguments", "{}");
							}
							acc.toolCalls[i++] = std::move(slot);
						}
					}
					if (!acc.thought.empty()) {
						appendStreaming(ColibriTranscriptLine::Kind::Thought, acc.thought);
					}
					if (!acc.content.empty()) {
						appendStreaming(ColibriTranscriptLine::Kind::Assistant, acc.content);
					}
				}
			} catch (const std::exception& e) {
				acc.parseError = e.what();
			}
		}
		return acc;
	};

	StreamResult result = runStream(true);
	if (result.finishReason == "http_error" &&
		result.parseError.find("tool") != std::string::npos) {
		appendLine(ColibriTranscriptLine::Kind::System,
				   "This model rejected tools - retrying as text only");
		result = runStream(false);
	}
	if (!result.parseError.empty()) {
		fail(result.parseError);
		return;
	}
	if (result.finishReason == "http_error") {
		fail(result.parseError.empty() ? "HTTP error" : result.parseError);
		return;
	}

	if (!result.toolCalls.empty()) {
		finishWithTools(result.content, result.toolCalls);
		return;
	}

	if (result.content.empty() && result.thought.empty()) {
		fail("empty response");
		return;
	}

	finishText(result.content);
}

} // namespace rigkit
