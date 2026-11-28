#pragma once

namespace probe
{
	// Registers the workshop event sinks. Call once, after game data is ready.
	// Returns false if any registration function could not be resolved.
	// a_disablePrevisOnScrap enables the experiment: after scrapping an object that
	// belongs to a precombine, clear that cell's visibilityData pointer.
	bool Install(bool a_disablePrevisOnScrap);
}
