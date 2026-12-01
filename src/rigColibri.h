#pragma once

#include <string>

#include "ColibriChat.h"
#include "ColibriPrefs.h"
#include "core/pack/IPack.h"

namespace rigkit {

class ColibriWindow;

/**
 * @brief Optional ImGui host for a local colibri model.
 * @details Ships the colibri runtime next to the exe via rigcolibri_deploy.
 *          Models download into a shared RigKit folder (prefs Models Dir) so
 *          apps on this machine reuse one copy. Chat is loopback only. File
 *          tools use **rigAcp** CodeBridge. Opt-in author tool.
 */
class rigColibri : public IPack {
  public:
	struct Options {
		bool registerWindow = true;
		bool windowVisible = true;
		std::string workspace; ///< Seeds prefs; empty = AppPaths::getUserDataDir().
	};

	rigColibri();
	explicit rigColibri(Options opts);

	bool init() override;
	void setup() override;
	void cleanup() override;

	ColibriPrefs& prefs() { return m_prefs; }
	const ColibriPrefs& prefs() const { return m_prefs; }
	ColibriWindow* window() const { return m_window; }

	/** @brief Register an OpenAI tool after setupAll (main-thread fn). */
	void addTool(ColibriToolDef tool);

  private:
	void applyPrefsToWindow();
	void registerBuiltinTools();

	Options m_opts;
	ColibriPrefs m_prefs;
	ColibriWindow* m_window = nullptr;
};

} // namespace rigkit
