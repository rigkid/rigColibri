#pragma once

#include <string>

#include "core/json.h"

namespace rigkit {

/// Lenient field readers for `coli ... --json` output: a missing key or wrong type never throws.
inline std::string jsonString(const json& obj, const char* key, const std::string& fallback = {}) {
	if (!obj.is_object() || !obj.contains(key) || obj[key].is_null() || !obj[key].is_string()) {
		return fallback;
	}
	return obj[key].get<std::string>();
}

inline json jsonObject(const json& obj, const char* key) {
	if (!obj.is_object() || !obj.contains(key) || !obj[key].is_object()) {
		return json::object();
	}
	return obj[key];
}

inline double jsonNumber(const json& obj, const char* key, double fallback = 0.0) {
	if (!obj.is_object() || !obj.contains(key) || obj[key].is_null() || !obj[key].is_number()) {
		return fallback;
	}
	return obj[key].get<double>();
}

/**
 * @brief Extract the last valid JSON object (or array when @p allowArray) from mixed CLI output.
 * @details Ignores braces inside non-JSON warnings, Python tracebacks (e.g. `f"{error}"`), and
 * trailing log lines. Returns false when no valid JSON payload appears in @p text.
 */
bool parseJsonFromOutput(const std::string& text, json& out, bool allowArray = false);

/**
 * @brief Short, readable error summary from non-JSON `coli` CLI output (e.g. a Python traceback).
 * @details Prefers the last meaningful error line (plus a `see ...serve.log` hint when present)
 * rather than dumping a raw traceback or a misleading JSON syntax error.
 */
std::string summarizeCliError(const std::string& text, const std::string& fallback);

} // namespace rigkit
