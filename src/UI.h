#pragma once

namespace ui
{
	// Adds the settings page to F4SE Menu Framework if it is installed. Call after
	// all plugins have loaded (F4SE kPostLoad / kPostPostLoad); safe to call twice.
	void Register();
}
