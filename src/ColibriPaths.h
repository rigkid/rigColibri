#pragma once

#include <cstdint>
#include <string>

namespace rigkit {
namespace ColibriPaths {

/** @brief Shipped engines + coli scripts: `<exeDir>/data/colibri/runtime`. */
std::string runtimeDir();

/** @brief COLI_SETUP_HOME under user data: `.../colibri/home` (per-app). */
std::string homeDir();

/**
 * @brief Shared model download root (all RigKit apps).
 * @details Default: `%LOCALAPPDATA%/RigKit/colibri/models` (Windows),
 *          `~/Library/Application Support/RigKit/colibri/models` (macOS),
 *          `~/.local/share/RigKit/colibri/models` (Linux). Override via
 *          setModelsDir / Preferences Models Dir / RIGCOLIBRI_MODELS_DIR.
 */
std::string defaultModelsDir();

/** @brief Effective models directory (override, else env, else default). */
std::string modelsDir();

/**
 * @brief Prefer this absolute path for models (empty clears).
 * @details Called from prefs apply - not a second scene of truth in the window.
 */
void setModelsDir(const std::string& absoluteOrEmpty);

/** @brief Ensure home + models directories exist. */
bool ensureSandbox();

/** @brief True when runtimeDir() contains a coli launcher. */
bool runtimePresent();

/** @brief Absolute path to the coli Python script (or empty). */
std::string coliScript();

/**
 * @brief Python interpreter for coli (Windows embed first, then PATH).
 * @return Empty when none found.
 */
std::string pythonExe();

/** @brief True when the sandbox root is writable. */
bool sandboxWritable();

/** @brief Free bytes under the models parent directory (0 on failure). */
std::uint64_t freeBytesForModels();

} // namespace ColibriPaths
} // namespace rigkit
