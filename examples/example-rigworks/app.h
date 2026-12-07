#pragma once

#include "core/IApp.h"

class ColibriRigWorksApp : public rigkit::IApp {
  public:
	void parseCommandLineArgs(const rigkit::CommandLineArgs& args) override;
	void setup() override;

	bool failed() const { return m_failed; }

  private:
	bool m_smoke = false;
	bool m_failed = false;
};
