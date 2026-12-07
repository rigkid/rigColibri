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

} // namespace rigkit
