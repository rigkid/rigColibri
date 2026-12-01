#include "ColibriRuntime.h"

#include "ColibriHttp.h"
#include "ColibriPaths.h"

#include <chrono>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <spdlog/spdlog.h>
#include <thread>

namespace rigkit {
namespace fs = std::filesystem;

namespace {

bool isPyLauncher(const std::string& python) {
	const auto name = fs::path(python).filename().string();
#if defined(_WIN32)
	return name == "py.exe" || name == "py";
#else
	return name == "py";
#endif
}

std::string jsonString(const json& obj, const char* key, const std::string& fallback = {}) {
	if (!obj.is_object() || !obj.contains(key) || obj[key].is_null() || !obj[key].is_string()) {
		return fallback;
	}
	return obj[key].get<std::string>();
}

json jsonObject(const json& obj, const char* key) {
	if (!obj.is_object() || !obj.contains(key) || !obj[key].is_object()) {
		return json::object();
	}
	return obj[key];
}

std::uint16_t portFromOpenAiUrl(const std::string& url) {
	// http://127.0.0.1:53893/v1
	const auto scheme = url.find("://");
	if (scheme == std::string::npos) {
		return 0;
	}
	const auto hostStart = scheme + 3;
	const auto colon = url.find(':', hostStart);
	if (colon == std::string::npos) {
		return 0;
	}
	const auto path = url.find('/', colon + 1);
	const std::string portStr =
		path == std::string::npos ? url.substr(colon + 1) : url.substr(colon + 1, path - colon - 1);
	try {
		const int p = std::stoi(portStr);
		if (p > 0 && p < 65536) {
			return static_cast<std::uint16_t>(p);
		}
	} catch (...) {
	}
	return 0;
}

std::string trimCopy(std::string s) {
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
		s.erase(s.begin());
	}
	while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
		s.pop_back();
	}
	return s;
}

std::string lowerCopy(std::string s) {
	for (char& c : s) {
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	return s;
}

bool isArmHost() {
#if defined(__aarch64__) || defined(__arm__) || defined(_M_ARM64) || defined(_M_ARM)
	return true;
#else
	return false;
#endif
}

/** @brief Replace or insert `--flag value` in a coli argv JSON array. */
void setArgPair(json& args, const std::string& flag, const std::string& value) {
	if (!args.is_array()) {
		args = json::array();
	}
	for (size_t i = 0; i + 1 < args.size(); ++i) {
		if (args[i].is_string() && args[i].get<std::string>() == flag) {
			args[i + 1] = value;
			return;
		}
	}
	args.push_back(flag);
	args.push_back(value);
}

bool looksLikeModelDir(const fs::path& dir) {
	std::error_code ec;
	if (!fs::is_directory(dir, ec)) {
		return false;
	}
	if (fs::is_regular_file(dir / "config.json", ec)) {
		return true;
	}
	if (fs::is_regular_file(dir / "gguf.json", ec)) {
		return true;
	}
	for (const auto& ent : fs::directory_iterator(dir, ec)) {
		if (ec) {
			break;
		}
		if (!ent.is_regular_file(ec)) {
			continue;
		}
		const auto ext = ent.path().extension().string();
		if (ext == ".gguf" || ext == ".GGUF") {
			return true;
		}
	}
	return false;
}

} // namespace

ColibriRuntime::~ColibriRuntime() {
	std::lock_guard lock(m_mu);
	stopServeUnlocked();
	m_setup.stop();
}

std::string ColibriRuntime::lastError() const {
	std::lock_guard lock(m_mu);
	return m_lastError;
}

std::uint16_t ColibriRuntime::port() const {
	std::lock_guard lock(m_mu);
	return m_port;
}

std::string ColibriRuntime::modelId() const {
	std::lock_guard lock(m_mu);
	return m_modelId;
}

bool ColibriRuntime::serveRunning() const {
	std::lock_guard lock(m_mu);
	return m_serve.running();
}

bool ColibriRuntime::downloadRunning() const {
	std::lock_guard lock(m_mu);
	return m_setup.running();
}

std::vector<std::pair<std::string, std::string>> ColibriRuntime::baseEnv() const {
	std::vector<std::pair<std::string, std::string>> env;
	env.emplace_back("COLI_SETUP_HOME", ColibriPaths::homeDir());
	env.emplace_back("PYTHONPATH", ColibriPaths::runtimeDir());
	env.emplace_back("PYTHONUTF8", "1");

	// Belt-and-suspenders: coli start merges os.environ into the serve child.
	const std::string gpu = lowerCopy(trimCopy(m_gpuDevices));
	if (gpu == "none" || isArmHost()) {
		env.emplace_back("COLI_VULKAN", "0");
		env.emplace_back("COLI_CUDA", "0");
	} else if (!gpu.empty() && gpu != "auto") {
		env.emplace_back("COLI_GPUS", gpu);
		const auto comma = gpu.find(',');
		const std::string primary = comma == std::string::npos ? gpu : gpu.substr(0, comma);
		env.emplace_back("COLI_VK_DEV", primary);
		if (comma != std::string::npos) {
			std::string secondary = gpu.substr(comma + 1);
			const auto next = secondary.find(',');
			if (next != std::string::npos) {
				secondary = secondary.substr(0, next);
			}
			if (!secondary.empty() && secondary != primary) {
				env.emplace_back("COLI_VK_DEV2", secondary);
			}
		}
		env.emplace_back("COLI_VULKAN", "1");
	}
	return env;
}

void ColibriRuntime::setGpuDevices(std::string devices) {
	std::lock_guard lock(m_mu);
	m_gpuDevices = trimCopy(std::move(devices));
}

void ColibriRuntime::setBackend(std::string backend) {
	std::lock_guard lock(m_mu);
	m_backend = lowerCopy(trimCopy(std::move(backend)));
}

void ColibriRuntime::appendSetupBackendFlags(std::vector<std::string>& args) const {
	std::string backend = m_backend;
	if (isArmHost()) {
		backend = "cpu";
	}
	if (backend.empty() || backend == "auto") {
		return;
	}
	if (backend == "cpu" || backend == "none") {
		args.emplace_back("--no-gpu");
		return;
	}
	args.emplace_back("--backend");
	args.emplace_back(backend);
}

bool ColibriRuntime::applyGpuToSetupConfigUnlocked() {
	const fs::path path = fs::path(ColibriPaths::homeDir()) / "setup.json";
	std::error_code ec;
	if (!fs::is_regular_file(path, ec)) {
		return true; // nothing to patch yet
	}
	std::ifstream in(path, std::ios::binary);
	if (!in) {
		m_lastError = "cannot read setup.json";
		return false;
	}
	json cfg;
	try {
		in >> cfg;
	} catch (const std::exception& e) {
		m_lastError = std::string("bad setup.json: ") + e.what();
		return false;
	}
	if (!cfg.is_object()) {
		m_lastError = "setup.json is not an object";
		return false;
	}

	json args = cfg.contains("args") && cfg["args"].is_array() ? cfg["args"] : json::array();
	json env = cfg.contains("env") && cfg["env"].is_object() ? cfg["env"] : json::object();

	std::string gpu = lowerCopy(trimCopy(m_gpuDevices));
	if (isArmHost()) {
		gpu = "none";
	}
	if (!gpu.empty()) {
		setArgPair(args, "--gpu", gpu);
		if (gpu == "none") {
			env["COLI_VULKAN"] = "0";
			env["COLI_CUDA"] = "0";
			env.erase("COLI_VK_DEV");
			env.erase("COLI_VK_DEV2");
			env.erase("COLI_GPUS");
			env.erase("COLI_GPU");
		} else if (gpu == "auto") {
			env.erase("COLI_VK_DEV");
			env.erase("COLI_VK_DEV2");
			env.erase("COLI_GPUS");
			env.erase("COLI_GPU");
		} else {
			env["COLI_GPUS"] = gpu;
			const auto comma = gpu.find(',');
			const std::string primary = comma == std::string::npos ? gpu : gpu.substr(0, comma);
			env["COLI_VK_DEV"] = primary;
			if (comma != std::string::npos) {
				std::string secondary = gpu.substr(comma + 1);
				const auto next = secondary.find(',');
				if (next != std::string::npos) {
					secondary = secondary.substr(0, next);
				}
				if (!secondary.empty() && secondary != primary) {
					env["COLI_VK_DEV2"] = secondary;
				} else {
					env.erase("COLI_VK_DEV2");
				}
			} else {
				env.erase("COLI_VK_DEV2");
			}
			if (cfg.value("backend", "") == "vulkan" || env.value("COLI_VULKAN", "") == "1") {
				env["COLI_VULKAN"] = "1";
			}
		}
	}

	cfg["args"] = std::move(args);
	cfg["env"] = std::move(env);

	std::ofstream out(path, std::ios::binary | std::ios::trunc);
	if (!out) {
		m_lastError = "cannot write setup.json";
		return false;
	}
	out << cfg.dump(2);
	spdlog::info("[rigColibri] setup.json gpu={} backend={}", gpu.empty() ? "(unchanged)" : gpu,
				 cfg.value("backend", std::string{}));
	return true;
}

std::vector<std::string> ColibriRuntime::pythonPrefix() const {
	std::vector<std::string> args;
	if (isPyLauncher(m_python)) {
		args.emplace_back("-3");
	}
	return args;
}

bool ColibriRuntime::prepareUnlocked() {
	m_lastError.clear();
	if (!ColibriPaths::ensureSandbox()) {
		m_lastError = "cannot create colibri sandbox under user data";
		return false;
	}
	if (!ColibriPaths::runtimePresent()) {
		m_lastError = "colibri runtime missing under data/colibri/runtime (rebuild with "
					  "rigcolibri_deploy)";
		return false;
	}
	m_coli = ColibriPaths::coliScript();
	m_python = ColibriPaths::pythonExe();
	if (m_python.empty()) {
		m_lastError = "Python 3 not found (embeddable runtime/python or PATH)";
		return false;
	}
	return true;
}

bool ColibriRuntime::prepare() {
	std::lock_guard lock(m_mu);
	return prepareUnlocked();
}

bool ColibriRuntime::runCaptureUnlocked(const std::vector<std::string>& coliArgs,
										std::string& stdoutText, int timeoutMs) {
	stdoutText.clear();
	if (!prepareUnlocked()) {
		return false;
	}

	std::vector<std::string> args = pythonPrefix();
	args.push_back(m_coli);
	args.insert(args.end(), coliArgs.begin(), coliArgs.end());

	ProcessStdio proc;
	if (!proc.start(m_python, args, ColibriPaths::runtimeDir(), baseEnv())) {
		m_lastError = "failed to spawn coli";
		return false;
	}

	const auto deadline =
		std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	while (proc.running()) {
		proc.readAvailable(stdoutText);
		if (std::chrono::steady_clock::now() > deadline) {
			proc.stop();
			m_lastError = "coli timed out";
			return false;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	proc.readAvailable(stdoutText);
	return true;
}

bool ColibriRuntime::listInstalledModels(std::vector<ColibriModelInfo>& out) {
	out.clear();
	std::error_code ec;
	const fs::path root(ColibriPaths::modelsDir());
	if (!fs::is_directory(root, ec)) {
		return true;
	}
	for (const auto& ent : fs::directory_iterator(root, ec)) {
		if (ec || !ent.is_directory(ec)) {
			continue;
		}
		if (!looksLikeModelDir(ent.path())) {
			continue;
		}
		ColibriModelInfo info;
		info.id = ent.path().filename().string();
		info.name = info.id;
		info.path = ent.path().lexically_normal().string();
		info.installed = true;
		info.fits = true;
		info.status = "installed";
		out.push_back(std::move(info));
	}
	return true;
}

bool ColibriRuntime::listCatalogModels(std::vector<ColibriModelInfo>& out) {
	out.clear();
	std::string text;
	{
		std::lock_guard lock(m_mu);
		if (!runCaptureUnlocked({"setup", "--list", "--json"}, text, 180000)) {
			return false;
		}
	}

	const auto start = text.find_first_of("[{");
	if (start == std::string::npos) {
		std::lock_guard lock(m_mu);
		m_lastError = "coli setup --list returned no JSON";
		spdlog::warn("[rigColibri] list output: {}", text.substr(0, 400));
		return false;
	}
	json root;
	try {
		root = json::parse(text.substr(start));
	} catch (const std::exception& e) {
		std::lock_guard lock(m_mu);
		m_lastError = std::string("bad list JSON: ") + e.what();
		return false;
	}

	json arr = json::array();
	if (root.is_array()) {
		arr = root;
	} else if (root.is_object() && root.contains("models") && root["models"].is_array()) {
		arr = root["models"];
	} else {
		std::lock_guard lock(m_mu);
		m_lastError = "unexpected list JSON shape";
		return false;
	}

	std::vector<ColibriModelInfo> installed;
	listInstalledModels(installed);

	for (const auto& row : arr) {
		if (!row.is_object()) {
			continue;
		}
		ColibriModelInfo info;
		info.id = row.value("id", "");
		info.name = row.value("name", info.id);
		info.downloadGb = row.value("download_gb", 0.0);
		info.status = row.value("status", "");
		info.fits = row.value("fits", false);
		info.recommended = row.value("recommended", false);
		info.reason = row.value("reason", "");
		if (row.contains("estimate") && row["estimate"].is_object()) {
			info.estimateWhere = row["estimate"].value("where", "");
			info.estimateTokS = row["estimate"].value("tok_s", 0.0);
		}
		for (const auto& local : installed) {
			if (local.id == info.id) {
				info.installed = true;
				info.path = local.path;
				break;
			}
		}
		if (!info.id.empty()) {
			out.push_back(std::move(info));
		}
	}
	return true;
}

void ColibriRuntime::setContextTokens(int n) {
	std::lock_guard lock(m_mu);
	m_contextTokens = n > 0 ? n : 4096;
}

bool ColibriRuntime::selectInstalledModel(const std::string& modelDir, std::uint16_t port) {
	if (modelDir.empty()) {
		std::lock_guard lock(m_mu);
		m_lastError = "model dir empty";
		return false;
	}
	std::string text;
	std::lock_guard lock(m_mu);
	m_setup.stop();
	m_port = port;
	m_modelId = fs::path(modelDir).filename().string();
	std::vector<std::string> args = {"setup",
									 "--yes",
									 "--model-dir",
									 modelDir,
									 "--dir",
									 ColibriPaths::modelsDir(),
									 "--host",
									 "127.0.0.1",
									 "--port",
									 std::to_string(port),
									 "--ctx",
									 std::to_string(m_contextTokens),
									 "--no-start"};
	appendSetupBackendFlags(args);
	if (!runCaptureUnlocked(args, text, 180000)) {
		if (m_lastError.empty()) {
			m_lastError = "coli setup --model-dir failed";
		}
		return false;
	}
	if (!applyGpuToSetupConfigUnlocked()) {
		return false;
	}
	return true;
}

bool ColibriRuntime::startModelDownload(const std::string& modelId, std::uint16_t port) {
	if (modelId.empty()) {
		std::lock_guard lock(m_mu);
		m_lastError = "model id empty";
		return false;
	}
	std::lock_guard lock(m_mu);
	if (!prepareUnlocked()) {
		return false;
	}
	m_setup.stop();
	m_port = port;
	m_modelId = modelId;

	std::vector<std::string> coliArgs = {"setup",
										 "--yes",
										 "--model",
										 modelId,
										 "--dir",
										 ColibriPaths::modelsDir(),
										 "--host",
										 "127.0.0.1",
										 "--port",
										 std::to_string(port),
										 "--ctx",
										 std::to_string(m_contextTokens),
										 "--no-start"};
	appendSetupBackendFlags(coliArgs);

	std::vector<std::string> args = pythonPrefix();
	args.push_back(m_coli);
	args.insert(args.end(), coliArgs.begin(), coliArgs.end());

	if (!m_setup.start(m_python, args, ColibriPaths::runtimeDir(), baseEnv())) {
		m_lastError = "failed to start coli setup";
		return false;
	}
	return true;
}

void ColibriRuntime::cancelModelDownload() {
	std::lock_guard lock(m_mu);
	m_setup.stop();
}

bool ColibriRuntime::statusJson(json& out) {
	std::string text;
	{
		std::lock_guard lock(m_mu);
		if (!runCaptureUnlocked({"status", "--json"}, text, 60000)) {
			return false;
		}
	}
	const auto start = text.find('{');
	if (start == std::string::npos) {
		std::lock_guard lock(m_mu);
		m_lastError = "coli status returned no JSON";
		return false;
	}
	try {
		out = json::parse(text.substr(start));
	} catch (const std::exception& e) {
		std::lock_guard lock(m_mu);
		m_lastError = std::string("bad status JSON: ") + e.what();
		return false;
	}
	return true;
}

bool ColibriRuntime::startServe() {
	std::string text;
	{
		std::lock_guard lock(m_mu);
		stopServeUnlocked();
		if (!prepareUnlocked()) {
			return false;
		}
		// coli start only reads setup.json - patch --gpu / device env first.
		if (!applyGpuToSetupConfigUnlocked()) {
			return false;
		}
		// coli start rejects --host/--port; setup.json owns the listen address.
		if (!runCaptureUnlocked({"start", "--background", "--no-browser", "--no-ui", "--json"},
								text, 120000)) {
			if (m_lastError.empty()) {
				m_lastError = "coli start failed";
			}
			return false;
		}
	}

	const auto start = text.find('{');
	if (start == std::string::npos) {
		std::lock_guard lock(m_mu);
		m_lastError = "coli start returned no JSON";
		spdlog::warn("[rigColibri] start output: {}", text.substr(0, 400));
		return false;
	}
	json root;
	try {
		root = json::parse(text.substr(start));
	} catch (const std::exception& e) {
		std::lock_guard lock(m_mu);
		m_lastError = std::string("bad start JSON: ") + e.what();
		return false;
	}

	const json urls = jsonObject(root, "urls");
	std::uint16_t port = portFromOpenAiUrl(jsonString(urls, "openai_base_url"));
	if (port == 0 && root.contains("port") && root["port"].is_number_integer()) {
		port = static_cast<std::uint16_t>(root["port"].get<int>());
	}
	if (port == 0) {
		json st;
		if (statusJson(st)) {
			port = portFromOpenAiUrl(
				jsonString(jsonObject(jsonObject(st, "server"), "urls"), "openai_base_url"));
			if (port == 0) {
				const json setup = jsonObject(st, "setup");
				if (setup.contains("port") && setup["port"].is_number_integer()) {
					port = static_cast<std::uint16_t>(setup["port"].get<int>());
				}
			}
		}
	}

	std::lock_guard lock(m_mu);
	m_port = port;
	if (m_port == 0) {
		m_lastError = "coli start did not report an OpenAI port";
		return false;
	}
	m_modelId = jsonString(root, "model_id");
	if (m_modelId.empty()) {
		m_modelId = jsonString(root, "model");
	}
	spdlog::info("[rigColibri] coli start state={} port={} log={}", jsonString(root, "state"),
				 m_port, jsonString(root, "log"));
	return true;
}

void ColibriRuntime::stopServeUnlocked() {
	if (prepareUnlocked()) {
		std::string ignored;
		runCaptureUnlocked({"stop"}, ignored, 30000);
	}
	m_serve.stop();
	m_setup.stop();
}

void ColibriRuntime::stopServe() {
	std::lock_guard lock(m_mu);
	stopServeUnlocked();
}

ColibriRuntime::Health ColibriRuntime::probeHealth(std::string& detail) const {
	detail.clear();
	std::uint16_t port = 0;
	{
		std::lock_guard lock(m_mu);
		port = m_port;
	}
	if (port == 0) {
		detail = "no port yet";
		return Health::Down;
	}
	ColibriHttpRequest req;
	req.host = "127.0.0.1";
	req.port = port;
	req.method = "GET";
	req.path = "/health";
	req.timeoutMs = 2000;
	const auto res = colibriHttp(req);
	if (res.error.empty() && res.status == 200) {
		detail = "healthy on 127.0.0.1:" + std::to_string(port);
		return Health::Ok;
	}
	if (res.status == 503) {
		detail = "loading engine on 127.0.0.1:" + std::to_string(port);
		return Health::Loading;
	}
	if (!res.error.empty()) {
		detail = "waiting for 127.0.0.1:" + std::to_string(port) + " (" + res.error + ")";
	} else {
		detail = "waiting for 127.0.0.1:" + std::to_string(port) + " (HTTP " +
				 std::to_string(res.status) + ")";
	}
	return Health::Loading;
}

bool ColibriRuntime::healthOk() const {
	std::string ignored;
	return probeHealth(ignored) == Health::Ok;
}

} // namespace rigkit
