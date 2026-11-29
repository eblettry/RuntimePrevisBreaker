#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace probe
{
	struct Config
	{
		// 0 = never touch previs, 1 = only when a precombined object is scrapped,
		// 2 = when any static/building-type object is scrapped (default).
		int  scrapMode{ 2 };
		// Also switch previs off for loaded cells whose precombines were already
		// broken (a precombined object in them is disabled or deleted).
		bool autoDetect{ true };
		// Only auto-fix cells that contain a workbench or are within settlementRadius
		// loaded grid cells of one. Scrapping always fixes its own cell.
		bool settlementsOnly{ false };
		int  settlementRadius{ 2 };
		// Detailed research dumps in the log.
		bool verbose{ false };
	};

	// Registers the workshop event sinks. Call once, after game data is ready.
	bool Install(const Config& a_config);

	// Main thread, once per frame (F4SE permanent task). Keeps previs off for
	// marked cells after they reload, and runs auto-detection.
	void OnFrame();

	// Live settings (the in-game menu changes them while playing). Thread-safe.
	Config GetConfig();
	void   SetConfig(const Config& a_config);

	// Forget every fixed cell. Their previs comes back the next time each cell
	// loads. Returns how many cells were forgotten.
	std::size_t ForgetAllCells();

	// Co-save support: cell form IDs that have previs switched off.
	std::vector<std::uint32_t> GetMarkedCellIDs();
	void                       AddMarkedCellIDs(const std::vector<std::uint32_t>& a_ids);
	void                       Revert();
}
