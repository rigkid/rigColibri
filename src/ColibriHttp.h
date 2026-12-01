#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rigkit {

/** @brief Loopback-only HTTP/1.1 client (plain TCP - never used for HTTPS). */
struct ColibriHttpResponse {
	int status = 0;
	std::string body;
	std::string error;
};

struct ColibriHttpRequest {
	std::string host = "127.0.0.1";
	std::uint16_t port = 8000;
	std::string method = "GET";
	std::string path = "/";
	std::string body;
	std::string contentType = "application/json";
	std::string authorization; ///< Full header value, e.g. "Bearer x" (optional).
	int timeoutMs = 120000;
};

/**
 * @brief Perform one HTTP/1.1 request to a loopback host.
 * @details Refuses non-loopback hosts. Used for coli /health and /v1/*.
 */
ColibriHttpResponse colibriHttp(const ColibriHttpRequest& req);

/**
 * @brief Same as colibriHttp, but streams the response body.
 * @param onBodyChunk Called for each body fragment after headers. Return false to abort.
 * @details @p out.body still accumulates the full body unless aborted early.
 */
ColibriHttpResponse colibriHttpStream(const ColibriHttpRequest& req,
									  const std::function<bool(const char*, size_t)>& onBodyChunk);

/** @brief Bind loopback port 0 and return the OS-assigned free port (0 on failure). */
std::uint16_t colibriClaimFreePort();

} // namespace rigkit
