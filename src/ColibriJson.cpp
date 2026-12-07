#include "ColibriJson.h"

#include <cctype>
#include <vector>

namespace rigkit {
namespace {

std::string trimLine(const std::string& s) {
	size_t a = 0;
	size_t b = s.size();
	while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) {
		++a;
	}
	while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) {
		--b;
	}
	return s.substr(a, b - a);
}

/// Find the matching closing `}` or `]` for `text[openPos]`, respecting JSON strings and escapes.
size_t findMatchingClose(const std::string& text, size_t openPos) {
	const char openCh = text[openPos];
	const char closeCh = (openCh == '{') ? '}' : ']';
	int depth = 0;
	bool inString = false;
	bool escape = false;
	for (size_t i = openPos; i < text.size(); ++i) {
		const char c = text[i];
		if (inString) {
			if (escape) {
				escape = false;
			} else if (c == '\\') {
				escape = true;
			} else if (c == '"') {
				inString = false;
			}
			continue;
		}
		if (c == '"') {
			inString = true;
		} else if (c == openCh) {
			++depth;
		} else if (c == closeCh) {
			--depth;
			if (depth == 0) {
				return i;
			}
		}
	}
	return std::string::npos;
}

} // namespace

bool parseJsonFromOutput(const std::string& text, json& out, bool allowArray) {
	bool found = false;
	json best;
	for (size_t i = 0; i < text.size(); ++i) {
		const char c = text[i];
		if (c != '{' && !(allowArray && c == '[')) {
			continue;
		}
		const size_t close = findMatchingClose(text, i);
		if (close == std::string::npos) {
			continue;
		}
		json parsed = json::parse(text.data() + i, text.data() + close + 1, nullptr, false);
		if (parsed.is_discarded()) {
			continue;
		}
		if (parsed.is_object() || (allowArray && parsed.is_array())) {
			best = std::move(parsed);
			found = true;
			i = close;
		}
	}
	if (found) {
		out = std::move(best);
	}
	return found;
}

std::string summarizeCliError(const std::string& text, const std::string& fallback) {
	std::vector<std::string> lines;
	size_t pos = 0;
	while (pos <= text.size()) {
		const size_t nl = text.find('\n', pos);
		const size_t end = (nl == std::string::npos) ? text.size() : nl;
		std::string line = trimLine(text.substr(pos, end - pos));
		if (!line.empty()) {
			lines.push_back(std::move(line));
		}
		if (nl == std::string::npos) {
			break;
		}
		pos = nl + 1;
	}
	if (lines.empty()) {
		return fallback;
	}

	std::string logHint;
	for (const std::string& l : lines) {
		if (l.find("serve.log") != std::string::npos) {
			logHint = l;
			break;
		}
	}

	const std::string& tail = lines.back();
	if (!logHint.empty() && logHint != tail) {
		return tail + "\n" + logHint;
	}
	return tail;
}

} // namespace rigkit
