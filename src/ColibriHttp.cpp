#include "ColibriHttp.h"

#include <chrono>
#include <cstring>
#include <sstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
static constexpr Socket kInvalid = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using Socket = int;
static constexpr Socket kInvalid = -1;
#endif

namespace rigkit {
namespace {

struct WinsockOnce {
	WinsockOnce() {
#if defined(_WIN32)
		WSADATA wsa{};
		WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
	}
};
static WinsockOnce g_winsock;

bool isLoopback(const std::string& host) {
	return host == "127.0.0.1" || host == "localhost" || host == "::1" || host == "[::1]";
}

void closeSock(Socket s) {
	if (s == kInvalid) {
		return;
	}
#if defined(_WIN32)
	closesocket(s);
#else
	close(s);
#endif
}

bool setNonBlocking(Socket s, bool on) {
#if defined(_WIN32)
	u_long mode = on ? 1 : 0;
	return ioctlsocket(s, FIONBIO, &mode) == 0;
#else
	int flags = fcntl(s, F_GETFL, 0);
	if (flags < 0) {
		return false;
	}
	if (on) {
		flags |= O_NONBLOCK;
	} else {
		flags &= ~O_NONBLOCK;
	}
	return fcntl(s, F_SETFL, flags) == 0;
#endif
}

bool waitReadable(Socket s, int timeoutMs) {
	fd_set fds;
	FD_ZERO(&fds);
	FD_SET(s, &fds);
	timeval tv{};
	tv.tv_sec = timeoutMs / 1000;
	tv.tv_usec = (timeoutMs % 1000) * 1000;
#if defined(_WIN32)
	return select(0, &fds, nullptr, nullptr, &tv) > 0;
#else
	return select(s + 1, &fds, nullptr, nullptr, &tv) > 0;
#endif
}

bool waitWritable(Socket s, int timeoutMs) {
	fd_set fds;
	FD_ZERO(&fds);
	FD_SET(s, &fds);
	timeval tv{};
	tv.tv_sec = timeoutMs / 1000;
	tv.tv_usec = (timeoutMs % 1000) * 1000;
#if defined(_WIN32)
	return select(0, nullptr, &fds, nullptr, &tv) > 0;
#else
	return select(s + 1, nullptr, &fds, nullptr, &tv) > 0;
#endif
}

bool sendAll(Socket s, const std::string& data, int timeoutMs) {
	size_t sent = 0;
	const auto deadline =
		std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	while (sent < data.size()) {
		if (std::chrono::steady_clock::now() > deadline) {
			return false;
		}
		if (!waitWritable(s, 1000)) {
			continue;
		}
#if defined(_WIN32)
		const int n = send(s, data.data() + sent, static_cast<int>(data.size() - sent), 0);
#else
		const ssize_t n = send(s, data.data() + sent, data.size() - sent, 0);
#endif
		if (n <= 0) {
			return false;
		}
		sent += static_cast<size_t>(n);
	}
	return true;
}

bool parseStatusLine(const std::string& headers, int& statusOut) {
	std::istringstream hs(headers);
	std::string statusLine;
	std::getline(hs, statusLine);
	if (!statusLine.empty() && statusLine.back() == '\r') {
		statusLine.pop_back();
	}
	std::istringstream sl(statusLine);
	std::string httpVer;
	sl >> httpVer >> statusOut;
	(void)httpVer;
	return statusOut > 0;
}

} // namespace

std::uint16_t colibriClaimFreePort() {
	Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == kInvalid) {
		return 0;
	}
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = htons(0);
	if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
		closeSock(s);
		return 0;
	}
	sockaddr_in got{};
#if defined(_WIN32)
	int len = sizeof(got);
#else
	socklen_t len = sizeof(got);
#endif
	if (getsockname(s, reinterpret_cast<sockaddr*>(&got), &len) != 0) {
		closeSock(s);
		return 0;
	}
	const auto port = static_cast<std::uint16_t>(ntohs(got.sin_port));
	closeSock(s);
	return port;
}

ColibriHttpResponse colibriHttpStream(const ColibriHttpRequest& req,
									  const std::function<bool(const char*, size_t)>& onBodyChunk) {
	ColibriHttpResponse out;
	if (!isLoopback(req.host)) {
		out.error = "refused non-loopback host";
		return out;
	}

	Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == kInvalid) {
		out.error = "socket failed";
		return out;
	}

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(req.port);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

	setNonBlocking(s, true);
	const int c = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
#if defined(_WIN32)
	const bool connecting = (c != 0) && (WSAGetLastError() == WSAEWOULDBLOCK);
#else
	const bool connecting = (c != 0) && (errno == EINPROGRESS);
#endif
	if (c != 0 && !connecting) {
		out.error = "connect failed";
		closeSock(s);
		return out;
	}
	if (!waitWritable(s, req.timeoutMs)) {
		out.error = "connect timeout";
		closeSock(s);
		return out;
	}
	setNonBlocking(s, false);

	std::ostringstream reqStream;
	reqStream << req.method << ' ' << req.path << " HTTP/1.1\r\n";
	reqStream << "Host: 127.0.0.1:" << req.port << "\r\n";
	reqStream << "Connection: close\r\n";
	if (!req.authorization.empty()) {
		reqStream << "Authorization: " << req.authorization << "\r\n";
	}
	if (!req.body.empty()) {
		reqStream << "Content-Type: " << req.contentType << "\r\n";
		reqStream << "Content-Length: " << req.body.size() << "\r\n";
	}
	reqStream << "\r\n";
	reqStream << req.body;
	const std::string wire = reqStream.str();
	if (!sendAll(s, wire, req.timeoutMs)) {
		out.error = "send failed";
		closeSock(s);
		return out;
	}

	std::string pending;
	char buf[4096];
	const auto deadline =
		std::chrono::steady_clock::now() + std::chrono::milliseconds(req.timeoutMs);
	bool headersDone = false;
	bool aborted = false;

	for (;;) {
		if (std::chrono::steady_clock::now() > deadline) {
			out.error = "read timeout";
			closeSock(s);
			return out;
		}
		if (!waitReadable(s, 1000)) {
			continue;
		}
#if defined(_WIN32)
		const int n = recv(s, buf, sizeof(buf), 0);
#else
		const ssize_t n = recv(s, buf, sizeof(buf), 0);
#endif
		if (n == 0) {
			break;
		}
		if (n < 0) {
			out.error = "recv failed";
			closeSock(s);
			return out;
		}

		if (!headersDone) {
			pending.append(buf, static_cast<size_t>(n));
			const auto hdrEnd = pending.find("\r\n\r\n");
			if (hdrEnd == std::string::npos) {
				continue;
			}
			const std::string headers = pending.substr(0, hdrEnd);
			if (!parseStatusLine(headers, out.status)) {
				out.error = "bad HTTP response";
				closeSock(s);
				return out;
			}
			const std::string bodyStart = pending.substr(hdrEnd + 4);
			pending.clear();
			headersDone = true;
			if (!bodyStart.empty()) {
				out.body.append(bodyStart);
				if (onBodyChunk && !onBodyChunk(bodyStart.data(), bodyStart.size())) {
					aborted = true;
					break;
				}
			}
			continue;
		}

		out.body.append(buf, static_cast<size_t>(n));
		if (onBodyChunk && !onBodyChunk(buf, static_cast<size_t>(n))) {
			aborted = true;
			break;
		}
	}
	closeSock(s);

	if (!headersDone) {
		out.error = "bad HTTP response";
		return out;
	}
	if (aborted && out.error.empty()) {
		out.error = "aborted";
	}
	return out;
}

ColibriHttpResponse colibriHttp(const ColibriHttpRequest& req) {
	return colibriHttpStream(req, nullptr);
}

} // namespace rigkit
