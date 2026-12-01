// In-game settings page for F4SE Menu Framework (optional).
//
// F4SEMenuFramework.h resolves everything from F4SEMenuFramework.dll at runtime,
// so if the framework is not installed this does nothing and the plugin keeps
// working from the INI alone.

#include "UI.h"

#include "Log.h"
#include "Probe.h"
#include "Settings.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

// The header names RE::InputEvent (from CommonLibF4) in one callback type; this
// plugin doesn't use CommonLibF4 or input callbacks, so a declaration is enough.
namespace RE
{
	class InputEvent;
}

#include "F4SEMenuFramework.h"  // NOMINMAX and the <codecvt> deprecation silencer are set in CMakeLists.txt

namespace ui
{
	namespace
	{
		void Apply(const probe::Config& a_config)
		{
			probe::SetConfig(a_config);
			settings::Save(a_config);
		}

		void __stdcall RenderSettings()
		{
			auto       config = probe::GetConfig();
			bool       changed = false;
			const auto fixedCount = probe::GetMarkedCellIDs().size();

			ImGuiMCP::Text("Previs is switched off in %zu cell(s) in this save.", fixedCount);
			ImGuiMCP::TextDisabled("Changes are saved to RuntimePrevisBreaker.ini right away.");
			ImGuiMCP::Spacing();

			ImGuiMCP::SeparatorText("This cell");
			const auto here = probe::GetCurrentCellInfo();
			if (here.formID == 0) {
				ImGuiMCP::TextDisabled("Load a save to manage the cell you're in.");
			} else {
				const char* status = !here.marked ? (here.excluded ? "previs on (excluded from auto-detection)" : "previs on")
				                     : here.manual ? "previs off (added manually)"
				                     : here.sticky ? "previs off (kept)"
				                                   : "previs off";
				ImGuiMCP::Text("You're in cell %08X (%s): %s", here.formID, here.interior ? "interior" : "exterior", status);
				if (!here.marked) {
					if (ImGuiMCP::Button("Switch previs off for this cell")) {
						probe::RequestMarkCurrentCell();
					}
					ImGuiMCP::SetItemTooltip("For broken previs the mod didn't catch on its own, e.g. objects removed\n"
											 "by another mod. Added manually, so it's never released automatically.");
				} else {
					if (ImGuiMCP::Button("Remove this cell from the list")) {
						probe::RequestUnmarkCurrentCell();
					}
					ImGuiMCP::SetItemTooltip("Previs comes back from the next time this cell loads, and automatic\n"
											 "detection leaves this cell alone from now on (undo on the Fixed cells\n"
											 "page). Scrapping here again switches previs off again.");
				}
				if (here.interior && !config.includeInteriors) {
					ImGuiMCP::TextDisabled("Interiors are excluded (\"Also fix interior cells\" is off), so this cell won't be changed.");
				}
			}

			ImGuiMCP::SeparatorText("When you scrap something");
			static const char* const kScrapModes[] = {
				"Never",
				"Only precombined objects",
				"Any building or static object (recommended)",
			};
			int scrapMode = std::clamp(config.scrapMode, 0, 2);
			if (ImGuiMCP::Combo("Switch previs off", &scrapMode, kScrapModes, 3)) {
				config.scrapMode = scrapMode;
				changed = true;
			}
			ImGuiMCP::SetItemTooltip("Which scrapped objects switch previs off for their cell.");

			ImGuiMCP::SeparatorText("Cells that were already broken");
			if (ImGuiMCP::Checkbox("Detect broken cells automatically", &config.autoDetect)) {
				changed = true;
			}
			ImGuiMCP::SetItemTooltip("Switch previs off in loaded cells where a precombined object was\n"
									 "removed earlier (scrapped before this mod, or deleted by a mod).");

			if (ImGuiMCP::Checkbox("Only in settlements", &config.settlementsOnly)) {
				changed = true;
			}
			ImGuiMCP::SetItemTooltip("Only auto-detect in cells with a workbench or near one.\n"
									 "Scrapping always fixes its own cell either way.");

			// Apply when the slider is released, not on every step while dragging.
			static int dragRadius = -1;
			int        radius = dragRadius >= 0 ? dragRadius : std::clamp(config.settlementRadius, 0, 5);
			ImGuiMCP::SliderInt("Settlement radius (cells)", &radius, 0, 5);
			dragRadius = ImGuiMCP::IsItemActive() ? radius : -1;
			if (ImGuiMCP::IsItemDeactivatedAfterEdit()) {
				config.settlementRadius = radius;
				changed = true;
			}
			ImGuiMCP::SetItemTooltip("How many cells around a workbench count as the settlement.");

			ImGuiMCP::SeparatorText("Interiors");
			if (ImGuiMCP::Checkbox("Also fix interior cells", &config.includeInteriors)) {
				changed = true;
			}
			ImGuiMCP::SetItemTooltip("Untick to leave all interiors alone (e.g. if another mod, like Scrap\n"
									 "Everything, handles previs there). Interior cells already on the list\n"
									 "get their previs back from their next load; tick again to restore.");

			if (probe::IsGuardianDetected()) {
				ImGuiMCP::SeparatorText("Precombine and Previs Guardian");
				if (config.respectGuardian && config.autoDetect) {
					ImGuiMCP::TextWrapped("Guardian is installed, so automatic detection is paused: Guardian keeps "
										  "previs on in cells that plugins broke, and this mod respects that. "
										  "Cells you scrap in are still fixed.");
				} else {
					ImGuiMCP::TextWrapped("Guardian is installed.");
				}
				if (ImGuiMCP::Checkbox("Pause automatic detection while Guardian is installed", &config.respectGuardian)) {
					changed = true;
				}
				ImGuiMCP::SetItemTooltip("Untick to auto-detect anyway. This mod will then switch previs off in\n"
										 "broken cells that Guardian is keeping on.");
			}

			ImGuiMCP::SeparatorText("Log");
			if (ImGuiMCP::Checkbox("Detailed log", &config.verbose)) {
				changed = true;
			}

			if (changed) {
				Apply(config);
			}

			ImGuiMCP::SeparatorText("Reset");
			static bool armed = false;
			if (!armed) {
				if (ImGuiMCP::Button("Forget all fixed cells...")) {
					armed = true;
				}
				ImGuiMCP::SetItemTooltip("Previs comes back in those cells the next time each one loads.\n"
										 "Useful after turning on \"Only in settlements\".");
			} else {
				char label[64];
				std::snprintf(label, sizeof(label), "Yes, forget %zu cell(s)", fixedCount);
				if (ImGuiMCP::Button(label)) {
					probe::ForgetAllCells();
					armed = false;
				}
				ImGuiMCP::SameLine();
				if (ImGuiMCP::Button("Cancel")) {
					armed = false;
				}
			}
			ImGuiMCP::TextWrapped("Cells that are still broken are detected again as you visit them, "
								  "following the settings above. Save your game to keep the change.");
		}

		void __stdcall RenderCells()
		{
			auto cells = probe::GetMarkedCells();
			std::sort(cells.begin(), cells.end(), [](const auto& a_lhs, const auto& a_rhs) { return a_lhs.formID < a_rhs.formID; });
			ImGuiMCP::Text("%zu cell(s) with previs switched off:", cells.size());
			ImGuiMCP::TextDisabled("Form IDs, for looking them up in xEdit. Details are in RuntimePrevisBreaker.log.");
			ImGuiMCP::TextDisabled("Cells are re-checked each session and removed once they're no longer broken");
			ImGuiMCP::TextDisabled("(e.g. after installing a previs patch), except \"kept\" ones: you scrapped a");
			ImGuiMCP::TextDisabled("building there that the game data doesn't record, so they stay until you forget them.");
			ImGuiMCP::Separator();
			// Fixed height, so the excluded list below stays visible.
			if (ImGuiMCP::BeginChild("cells", ImGuiMCP::ImVec2{ 0.0f, 220.0f })) {
				for (const auto& cell : cells) {
					if (cell.manual) {
						ImGuiMCP::Text("%08X  (manual)", cell.formID);
					} else if (cell.sticky) {
						ImGuiMCP::Text("%08X  (kept)", cell.formID);
					} else {
						ImGuiMCP::Text("%08X", cell.formID);
					}
				}
			}
			ImGuiMCP::EndChild();

			auto excluded = probe::GetExcludedCellIDs();
			std::sort(excluded.begin(), excluded.end());
			ImGuiMCP::SeparatorText("Excluded from auto-detection");
			if (excluded.empty()) {
				ImGuiMCP::TextDisabled("None. Cells you remove from the list with \"Remove this cell\" appear here.");
			} else {
				ImGuiMCP::TextDisabled("Removed by you; automatic detection leaves them alone.");
				for (const auto id : excluded) {
					ImGuiMCP::Text("%08X", id);
					ImGuiMCP::SameLine();
					char label[32];
					std::snprintf(label, sizeof(label), "Allow##%08X", id);
					if (ImGuiMCP::Button(label)) {
						probe::AllowCell(id);
					}
					ImGuiMCP::SetItemTooltip("Let automatic detection check this cell again.");
				}
			}
		}
	}

	void Register()
	{
		static bool registered = false;
		if (registered) {
			return;
		}
		if (!F4SEMenuFramework::IsInstalled()) {
			logger::Info("F4SE Menu Framework not found; settings are INI-only");
			return;
		}
		registered = true;
		F4SEMenuFramework::SetSection("Runtime Previs Breaker");
		F4SEMenuFramework::AddSectionItem("Settings", RenderSettings);
		F4SEMenuFramework::AddSectionItem("Fixed cells", RenderCells);
		logger::Info("F4SE Menu Framework found; added settings page");
	}
}
