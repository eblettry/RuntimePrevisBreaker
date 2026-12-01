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
		// Interior cells (e.g. The Mechanist's Lair). false = leave interiors
		// completely alone: no fixes on scrap, no auto-detection, and previs is no
		// longer switched off in interior cells already on the list.
		bool includeInteriors{ true };
		// If Precombine and Previs Guardian is installed, pause auto-detection
		// (it keeps plugin-broken cells' previs on deliberately). Scrapping is
		// still handled.
		bool respectGuardian{ true };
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

	// Precombine and Previs Guardian detection (set once all plugins have loaded).
	void SetGuardianDetected(bool a_detected);
	bool IsGuardianDetected();

	// True if auto-detection is currently running (enabled, and not paused for Guardian).
	bool AutoDetectActive();

	// Forget every fixed cell. Their previs comes back the next time each cell
	// loads. Returns how many cells were forgotten.
	std::size_t ForgetAllCells();

	// A cell with previs switched off. Sticky cells were marked by scrapping a
	// non-precombined building; nothing in the game data shows that damage, so
	// they are never removed by the per-session re-check.
	struct MarkedCell
	{
		std::uint32_t formID;
		bool          sticky;
		bool          manual{ false };  // added by the player from the menu (also sticky)
	};

	// The cell the player is standing in, for the menu.
	struct CurrentCellInfo
	{
		std::uint32_t formID{ 0 };  // 0 = unknown (e.g. main menu)
		bool          interior{ false };
		bool          marked{ false };
		bool          manual{ false };
		bool          sticky{ false };
		bool          excluded{ false };
	};

	CurrentCellInfo GetCurrentCellInfo();

	// Cells the player removed from the list: auto-detection leaves them alone.
	// Scrapping there or marking them manually lifts the exclusion. Saved in the co-save.
	std::vector<std::uint32_t> GetExcludedCellIDs();
	void                       AddExcludedCellIDs(const std::vector<std::uint32_t>& a_ids);
	void                       AllowCell(std::uint32_t a_cellID);  // lift an exclusion

	// Menu actions for the player's current cell; carried out on the main thread
	// on the next frame. Manual marks are never released by the re-check.
	void RequestMarkCurrentCell();
	void RequestUnmarkCurrentCell();

	std::vector<MarkedCell> GetMarkedCells();
	void                    AddMarkedCells(const std::vector<MarkedCell>& a_cells);

	// Co-save support (record version 1: IDs only, treated as non-sticky).
	std::vector<std::uint32_t> GetMarkedCellIDs();
	void                       AddMarkedCellIDs(const std::vector<std::uint32_t>& a_ids);
	void                       Revert();
}
