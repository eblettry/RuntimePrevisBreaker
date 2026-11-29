#pragma once

#include "Probe.h"

namespace settings
{
	// Data/F4SE/Plugins/RuntimePrevisBreaker.ini
	probe::Config Load();
	bool          LoadResetFixedCells();

	// Writes the settings back to the INI (used by the in-game menu).
	void Save(const probe::Config& a_config);
}
