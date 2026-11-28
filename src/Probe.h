#pragma once

namespace probe
{
	// Registers the workshop event sinks. Call once, after game data is ready.
	// Returns false if any registration function could not be resolved.
	bool Install();
}
