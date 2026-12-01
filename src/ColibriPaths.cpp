#include "ColibriPaths.h"

#include "ProcessStdio.h"
#include "core/util/AppPaths.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <pwd.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

namespace rigkit {
namespace ColibriPaths {
namespace fs = std::filesystem;

namespace {

std::string g_modelsOverride;

std::string homeFromEnv() {
#if defined(_WIN32)
	if (const char* profile = std::getenv("USERPROFILE"); profile && *profile) {
		return profile;
	}
#else
	if (const char* home = std::getenv("HOME"); home && *home) {
		return home;
	}
	if (const passwd* pw = getpwuid(getuid())) {
		if (pw->pw_dir && *pw->pw_dir) {
			return pw->pw_dir;
		}
	}
#endif
	return {};
}

std::string sharedDataRoot() {
#if defined(_WIN32)
	if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) {
		return (fs::path(local) / "RigKit").string();
	}
	const std::string home = homeFromEnv();
	if (!home.empty()) {
		return (fs::path(home) / "AppData" / "Local" / "RigKit").string();
	}
#elif defined(__APPLE__)
	const std::string home = homeFromEnv();
	if (!home.empty()) {
		return (fs::path(home) / "Library" / "Application Support" / "RigKit").string();
	}
#else
	if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
		return (fs::path(xdg) / "RigKit").string();
	}
	const std::string home = homeFromEnv();
	if (!home.empty()) {
		return (fs::path(home) / ".local" / "share" / "RigKit").string();
	}
#endif
	return AppPaths::joinPath(AppPaths::getUserDataDir(), "RigKit");
}

} // namespace

std::string runtimeDir() {
	return AppPaths::joinPath(AppPaths::getDataDir(), "colibri/runtime");
}

std::string homeDir() {
	return AppPaths::joinPath(AppPaths::getUserDataDir(), "colibri/home");
}

std::string defaultModelsDir() {
	return (fs::path(sharedDataRoot()) / "colibri" / "models").lexically_normal().string();
}

void setModelsDir(const std::string& absoluteOrEmpty) {
	if (absoluteOrEmpty.empty()) {
		g_modelsOverride.clear();
		return;
	}
	fs::path p(absoluteOrEmpty);
	if (p.is_relative()) {
		p = fs::path(AppPaths::getExecutableDir()) / p;
	}
	g_modelsOverride = p.lexically_normal().string();
}

std::string modelsDir() {
	if (!g_modelsOverride.empty()) {
		return g_modelsOverride;
	}
	if (const char* env = std::getenv("RIGCOLIBRI_MODELS_DIR"); env && *env) {
		fs::path p(env);
		if (p.is_relative()) {
			p = fs::path(AppPaths::getExecutableDir()) / p;
		}
		return p.lexically_normal().string();
	}
	return defaultModelsDir();
}

bool ensureSandbox() {
	std::error_code ec;
	fs::create_directories(homeDir(), ec);
	if (ec) {
		return false;
	}
	fs::create_directories(modelsDir(), ec);
	return !ec;
}

bool runtimePresent() {
	return !coliScript().empty();
}

std::string coliScript() {
	const fs::path root(runtimeDir());
	const fs::path script = root / "coli";
	std::error_code ec;
	if (fs::is_regular_file(script, ec)) {
		return script.string();
	}
	return {};
}

std::string pythonExe() {
#if defined(_WIN32)
	{
		const fs::path embed = fs::path(runtimeDir()) / "python" / "python.exe";
		std::error_code ec;
		if (fs::is_regular_file(embed, ec)) {
			return embed.string();
		}
	}
	std::string found;
	if (findBinaryOnPath(found, {"py.exe", "python.exe", "python3.exe"})) {
		return found;
	}
#else
	std::string found;
	if (findBinaryOnPath(found, {"python3", "python"})) {
		return found;
	}
#endif
	return {};
}

bool sandboxWritable() {
	if (!ensureSandbox()) {
		return false;
	}
	const fs::path probe = fs::path(homeDir()) / ".write_probe";
	{
		std::ofstream out(probe, std::ios::binary | std::ios::trunc);
		if (!out) {
			return false;
		}
		out << 'x';
	}
	std::error_code ec;
	fs::remove(probe, ec);
	return true;
}

std::uint64_t freeBytesForModels() {
	std::error_code ec;
	const fs::path p = fs::path(modelsDir());
	fs::create_directories(p, ec);
#if defined(_WIN32)
	ULARGE_INTEGER freeBytes{};
	if (GetDiskFreeSpaceExA(p.string().c_str(), &freeBytes, nullptr, nullptr)) {
		return static_cast<std::uint64_t>(freeBytes.QuadPart);
	}
	return 0;
#else
	struct statvfs st {};
	if (statvfs(p.c_str(), &st) == 0) {
		return static_cast<std::uint64_t>(st.f_bavail) * static_cast<std::uint64_t>(st.f_frsize);
	}
	return 0;
#endif
}

} // namespace ColibriPaths
} // namespace rigkit
