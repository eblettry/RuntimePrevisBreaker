// Previs Probe: research build.
//
// Goal: find out, from real gameplay, what the engine does when a settlement
// object that belongs to a precombine is scrapped, so a later version can react
// to it (e.g. switch previs/precombines off for just that cell).
//
// It only reads memory and writes a log. It never modifies the game.
//
// What it logs:
//   * Entering workshop mode: a summary of the workshop's cell (previs/precombine
//     state, combined-geometry nodes, extra data) and a snapshot of every reference
//     in that cell (does it have its own 3D? where is that 3D attached?).
//   * Scrapping an object: the reference, its snapshot from before the scrap, the
//     cell summary after the scrap, and whether the reference shows up inside the
//     cell's "combined refs" / "previs refs" extra data.
//   * Placing an object: one line, so scraps and placements can be lined up.

#include "Probe.h"

#include "AddressLibrary.h"
#include "FormTypes.h"
#include "Game.h"
#include "Log.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <format>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace probe
{
	namespace
	{
		using namespace game;

		// ---- Address Library IDs: { Old-Gen 1.10.163, Next-Gen/Anniversary } ----
		struct IDPair
		{
			std::uint64_t og;
			std::uint64_t ng;
		};

		constexpr IDPair kRegisterForItemDestroyed{ 1367004, 2194930 };
		constexpr IDPair kRegisterForItemPlaced{ 849008, 2194926 };
		constexpr IDPair kRegisterForWorkshopModeEvent{ 275798, 2194946 };
		// Globals whose Address Library ID differs between Next-Gen (1.10.984) and
		// Anniversary (1.11.x): { Old-Gen, Next-Gen, Anniversary }.
		struct IDTriple
		{
			std::uint64_t og;
			std::uint64_t ng;
			std::uint64_t ae;

			[[nodiscard]] std::uintptr_t Address() const { return addrlib::Get().Address(og, ng, ae); }
		};

		constexpr IDTriple kTESSingleton{ 0, 2698044, 2698044 };          // TES*; Old-Gen ID not known
		constexpr IDTriple kPlayerSingleton{ 303410, 2690919, 4798212 };  // NiPointer<PlayerCharacter>
		constexpr IDTriple kAllForms{ 422985, 2689178, 4796465 };         // BSTHashMap<u32, TESForm*>*

		namespace TES
		{
			constexpr std::size_t gridCells = 0x18;     // GridCellArray*
			constexpr std::size_t interiorCell = 0x58;  // TESObjectCELL*
		}

		namespace GridCellArray
		{
			constexpr std::size_t dimension = 0x10;  // u32
			constexpr std::size_t cells = 0x18;      // TESObjectCELL*[dimension * dimension]
		}

		constexpr std::uint8_t kFormTypeCELL = 63;

		// ---- Formatting helpers --------------------------------------------
		std::string Hex(const void* a_ptr)
		{
			return a_ptr ? std::format("{:#x}", reinterpret_cast<std::uintptr_t>(a_ptr)) : "null";
		}

		std::string FormLabel(const void* a_form)
		{
			if (!a_form) {
				return "<none>";
			}
			return std::format("{:08X} [{}]", FormID(a_form), FormTypeName(FormType(a_form)));
		}

		std::string DecodeFormFlags(std::uint32_t a_flags)
		{
			std::string out = std::format("{:#010x}", a_flags);
			if (a_flags & TESForm::kDeleted) {
				out += " deleted";
			}
			if (a_flags & TESForm::kPersistent) {
				out += " persistent";
			}
			if (a_flags & TESForm::kInitiallyDisabled) {
				out += " disabled";
			}
			if (a_flags & TESForm::kIgnored) {
				out += " ignored";
			}
			return out;
		}

		std::string HexDump(const void* a_ptr, std::size_t a_size)
		{
			std::string out;
			for (std::size_t off = 0; off < a_size; off += 16) {
				std::uint8_t row[16]{};
				if (!SafeReadRaw(static_cast<const std::byte*>(a_ptr) + off, row, sizeof(row))) {
					out += std::format("\n        +{:03X}: <unreadable>", off);
					break;
				}
				out += std::format("\n        +{:03X}:", off);
				for (auto b : row) {
					out += std::format(" {:02X}", b);
				}
			}
			return out;
		}

		// "name < parent < grandparent ..." for an NiAVObject.
		std::string ParentChain(const void* a_node, int a_depth = 6)
		{
			std::string out;
			const void* node = a_node;
			for (int i = 0; node && i < a_depth; ++i) {
				auto name = NodeName(node);
				if (!out.empty()) {
					out += " < ";
				}
				out += name.empty() ? std::string("(unnamed)") : name;
				node = ReadPtr(node, NiAVObject::parent);
			}
			return out.empty() ? "(none)" : out;
		}

		const void* Ref3D(const void* a_ref)
		{
			return ReadPtr(ReadPtr(a_ref, TESObjectREFR::loadedData), LOADED_REF_DATA::data3D);
		}

		bool IsStaticLike(std::uint8_t a_type)
		{
			const char* name = FormTypeName(a_type);
			return std::strcmp(name, "STAT") == 0 || std::strcmp(name, "SCOL") == 0 ||
			       std::strcmp(name, "MSTT") == 0 || std::strcmp(name, "FURN") == 0 ||
			       std::strcmp(name, "CONT") == 0 || std::strcmp(name, "ACTI") == 0 ||
			       std::strcmp(name, "MISC") == 0 || std::strcmp(name, "FLOR") == 0;
		}

		// 3D state of a reference: "none", "visible" or "CULLED" (app-culled bit set).
		enum class State3D
		{
			kNone,
			kVisible,
			kCulled
		};

		State3D Get3DState(const void* a_ref)
		{
			const void* obj3D = Ref3D(a_ref);
			if (!obj3D) {
				return State3D::kNone;
			}
			return (ReadOr<std::uint64_t>(obj3D, NiAVObject::flags, 0) & 1) ? State3D::kCulled : State3D::kVisible;
		}

		const char* StateName(State3D a_state)
		{
			switch (a_state) {
			case State3D::kVisible:
				return "visible";
			case State3D::kCulled:
				return "CULLED";
			default:
				return "none";
			}
		}

		struct ArrayView
		{
			const void*   data{ nullptr };
			std::uint32_t capacity{ 0 };
			std::uint32_t size{ 0 };
		};

		ArrayView ReadBSTArray(const void* a_base, std::size_t a_offset)
		{
			ArrayView view;
			const auto* arr = a_base ? static_cast<const std::byte*>(a_base) + a_offset : nullptr;
			view.data = ReadPtr(arr, BSTArray::data);
			view.capacity = ReadOr<std::uint32_t>(arr, BSTArray::capacity, 0);
			view.size = ReadOr<std::uint32_t>(arr, BSTArray::size, 0);
			if (view.size > view.capacity || view.size > 1'000'000) {
				view.size = 0;  // garbage
			}
			return view;
		}

		std::uint32_t CountChildren(const void* a_node, std::string* a_names = nullptr, int a_maxNames = 0)
		{
			if (!a_node) {
				return 0;
			}
			const auto* arr = static_cast<const std::byte*>(a_node) + NiNode::children;
			const void* data = ReadPtr(arr, NiTArray::data);
			const auto  capacity = ReadOr<std::uint16_t>(arr, NiTArray::capacity, 0);
			std::uint32_t count = 0;
			for (std::uint16_t i = 0; data && i < capacity; ++i) {
				const void* child = ReadPtr(data, i * sizeof(void*));
				if (!child) {
					continue;
				}
				if (a_names && static_cast<int>(count) < a_maxNames) {
					auto name = NodeName(child);
					*a_names += std::format("{}{}", count ? ", " : "", name.empty() ? "(unnamed)" : name);
				}
				++count;
			}
			return count;
		}

		// ---- Snapshot taken when workshop mode starts ------------------------
		struct RefSnapshot
		{
			std::uint32_t baseID{ 0 };
			std::uint8_t  baseType{ 0 };
			bool          had3D{ false };
			bool          culled{ false };
			std::string   chain;
		};

		std::mutex                                     g_configLock;
		Config                                         g_config;  // guarded by g_configLock (the menu edits it from the UI thread)

		Config Cfg()
		{
			std::scoped_lock lock{ g_configLock };
			return g_config;
		}
		std::mutex                                     g_lock;
		constexpr std::uint32_t kCellSticky = 1u << 0;  // never released by the re-check (non-precombined scrap, or manual)
		constexpr std::uint32_t kCellManual = 1u << 1;  // marked by the player from the menu

		// Menu requests, carried out on the main thread in OnFrame.
		enum class Request : int
		{
			kNone,
			kMarkCurrent,
			kUnmarkCurrent
		};
		std::atomic<int> g_request{ static_cast<int>(Request::kNone) };

		const void* PlayerCell()
		{
			static const std::uintptr_t playerGlobal = kPlayerSingleton.Address();
			const void* player = playerGlobal ? ReadPtr(reinterpret_cast<const void*>(playerGlobal), 0) : nullptr;
			const void* cell = ReadPtr(player, TESObjectREFR::parentCell);
			return cell && FormType(cell) == kFormTypeCELL ? cell : nullptr;
		}

		std::unordered_map<std::uint32_t, std::uint32_t> g_markedCells;  // cell formID -> CellFlag bits; previs switched off
		std::unordered_set<std::uint32_t>              g_revalidated;   // marked cells re-checked this session
		std::unordered_set<std::uint32_t>              g_excludedCells; // removed by the player: auto-detection skips them

		// Scrapping or marking a cell manually is a new decision by the player, so it
		// lifts an earlier exclusion.
		void LiftExclusion(std::uint32_t a_cellID)
		{
			std::scoped_lock lock{ g_lock };
			if (g_excludedCells.erase(a_cellID)) {
				logger::Info("FIX: cell {:08X} is no longer excluded from auto-detection", a_cellID);
			}
		}
		std::unordered_set<const void*>                g_checkedCells;  // auto-detect: already evaluated this session
		std::unordered_map<std::uint32_t, RefSnapshot> g_snapshots;     // ref formID -> state
		std::unordered_set<std::uint32_t>              g_snappedCells;  // cell formIDs

		// ---- The cell's CellCombinedRefs / CellPrevisRefs extra data -----------
		// Probe 0.2 showed both are BSExtraData (0x18 bytes) followed by a
		// BSTHashMap (BSTScatterTable):
		//   +0x18 pad, +0x24 u32 capacity, +0x28 u32 free, +0x2C u32 good,
		//   +0x30 sentinel*, +0x38 allocator pad, +0x40 entries*
		// Each entry is { key, value, next* }, but the key/value types are unknown,
		// so the entry size is inferred from where valid "next" pointers sit.
		struct HashTable
		{
			const void*   entries{ nullptr };
			std::uint64_t sentinel{ 0 };
			std::uint32_t capacity{ 0 };
			std::uint32_t used{ 0 };
			std::size_t   stride{ 0 };  // 0 = could not infer

			[[nodiscard]] bool Valid() const noexcept { return entries && capacity && stride; }

			[[nodiscard]] std::uint64_t Next(std::uint32_t a_slot) const noexcept
			{
				return ReadOr<std::uint64_t>(entries, a_slot * stride + stride - 8, 0);
			}

			[[nodiscard]] bool Occupied(std::uint32_t a_slot) const noexcept { return Next(a_slot) != 0; }
		};

		// a_map points at a BSTHashMap: +0x0C capacity, +0x10 free, +0x18 sentinel, +0x28 entries.
		HashTable ReadHashTableAt(const void* a_map)
		{
			HashTable table;
			if (!a_map) {
				return table;
			}
			table.capacity = ReadOr<std::uint32_t>(a_map, 0x0C, 0);
			const auto freeSlots = ReadOr<std::uint32_t>(a_map, 0x10, 0);
			table.sentinel = ReadOr<std::uint64_t>(a_map, 0x18, 0);
			table.entries = ReadPtr(a_map, 0x28);
			if (!table.entries || table.capacity == 0 || table.capacity > (1u << 24) ||
				(table.capacity & (table.capacity - 1)) != 0 || freeSlots > table.capacity) {
				table.capacity = 0;
				return table;
			}
			table.used = table.capacity - freeSlots;

			const auto base = reinterpret_cast<std::uint64_t>(table.entries);
			const auto checkSlots = std::min<std::uint32_t>(table.capacity, 512);
			for (std::size_t stride = 0x10; stride <= 0x48; stride += 8) {
				const auto end = base + std::uint64_t{ table.capacity } * stride;
				std::uint32_t occupied = 0;
				bool          ok = true;
				for (std::uint32_t i = 0; i < checkSlots && ok; ++i) {
					std::uint64_t next = 0;
					if (!SafeRead(table.entries, i * stride + stride - 8, next)) {
						ok = false;
						break;
					}
					if (next == 0) {
						continue;  // empty slot
					}
					++occupied;
					const bool inTable = next >= base && next < end && (next - base) % stride == 0;
					ok = next == table.sentinel || inTable;
				}
				if (ok && occupied > 0) {
					table.stride = stride;
					break;
				}
			}
			return table;
		}

		// CRC32 (poly 0xEDB88320, init 0, no final xor) over the key bytes: the hash
		// BSTHashMap uses for integer keys (CommonLibF4 BSCRC32).
		std::uint32_t BSCRC32(std::uint32_t a_key)
		{
			std::uint32_t hash = 0;
			for (int i = 0; i < 4; ++i) {
				hash ^= (a_key >> (i * 8)) & 0xFF;
				for (int bit = 0; bit < 8; ++bit) {
					hash = (hash >> 1) ^ (0xEDB88320u & (0u - (hash & 1)));
				}
			}
			return hash;
		}

		// Looks a form up in the game's global form table (BSTHashMap<u32, TESForm*>,
		// entries { u32 key; TESForm* value @8; next* @0x10 }). Only live forms are in
		// it, so the result is never a freed object. Returns null if not found.
		const void* LookupForm(std::uint32_t a_formID);

		// The cell extra data is a BSExtraData header (0x18 bytes) followed by the map.
		HashTable ReadHashTable(const void* a_extra)
		{
			return a_extra ? ReadHashTableAt(static_cast<const std::byte*>(a_extra) + 0x18) : HashTable{};
		}

		// Looks for a pointer or form ID inside the key/value part of every entry.
		// Returns the slot index, or -1.
		std::int64_t FindInTable(const HashTable& a_table, std::uint64_t a_ptr, std::uint32_t a_formID, std::size_t* a_offset = nullptr)
		{
			if (!a_table.Valid()) {
				return -1;
			}
			for (std::uint32_t slot = 0; slot < a_table.capacity; ++slot) {
				if (!a_table.Occupied(slot)) {
					continue;
				}
				for (std::size_t off = 0; off + 4 <= a_table.stride - 8; off += 4) {
					const std::size_t at = slot * a_table.stride + off;
					std::uint64_t     q = 0;
					std::uint32_t     d = 0;
					if (a_ptr && off % 8 == 0 && SafeRead(a_table.entries, at, q) && q == a_ptr) {
						if (a_offset) {
							*a_offset = off;
						}
						return slot;
					}
					if (a_formID && SafeRead(a_table.entries, at, d) && d == a_formID) {
						if (a_offset) {
							*a_offset = off;
						}
						return slot;
					}
				}
			}
			return -1;
		}

		void DescribeTable(const char* a_label, const void* a_extra)
		{
			if (!a_extra) {
				logger::Info("    {}: none", a_label);
				return;
			}
			const auto table = ReadHashTable(a_extra);
			logger::Info("    {}: capacity={} used={} entries={} entrySize={}",
				a_label, table.capacity, table.used, Hex(table.entries),
				table.stride ? std::format("{:#x}", table.stride) : std::string("unknown"));
			if (!table.Valid()) {
				logger::Info("      raw header:{}", HexDump(a_extra, 0x48));
				return;
			}
			int shown = 0;
			for (std::uint32_t slot = 0; slot < table.capacity && shown < 6; ++slot) {
				if (!table.Occupied(slot)) {
					continue;
				}
				const auto* entry = static_cast<const std::byte*>(table.entries) + slot * table.stride;
				std::string decoded;
				// If the first qword is a form, name it; that's the most likely key type.
				const void* maybeForm = ReadPtr(entry, 0);
				const auto  type = FormType(maybeForm);
				if (maybeForm && type < 159) {
					decoded = std::format("  (first qword looks like form {})", FormLabel(maybeForm));
				}
				logger::Info("      slot {}:{}{}", slot, HexDump(entry, table.stride), decoded);
				++shown;
			}
		}

		void FindRefInTable(const char* a_label, const void* a_extra, const void* a_ref)
		{
			const auto table = ReadHashTable(a_extra);
			if (!table.Valid()) {
				logger::Info("    {}: table unreadable", a_label);
				return;
			}
			std::size_t offset = 0;
			const auto  slot = FindInTable(table, reinterpret_cast<std::uint64_t>(a_ref), FormID(a_ref), &offset);
			if (slot < 0) {
				logger::Info("    {}: scrapped ref NOT in table ({} entries)", a_label, table.used);
				return;
			}
			const auto* entry = static_cast<const std::byte*>(table.entries) + slot * table.stride;
			logger::Info("    {}: scrapped ref FOUND in slot {} at entry offset {:#x}:{}", a_label, slot, offset, HexDump(entry, table.stride));
		}

		// CellCombinedRefs entries look like { u32 refFormID; u32 value; next* }.
		// The value's low 30 bits are shared by groups of refs (probably the hash in
		// the precombined mesh file name), the top 2 bits vary. List the scrapped
		// ref's group and the 3D state of every member.
		void DumpCombinedGroup(const void* a_cell, const void* a_ref)
		{
			const void* cellExtra = ReadPtr(a_cell, TESObjectCELL::extraList);
			const auto  table = ReadHashTable(FindExtra(cellExtra, ExtraType::kCellCombinedRefs));
			if (!table.Valid() || table.stride != 0x10) {
				return;
			}
			const auto slot = FindInTable(table, 0, FormID(a_ref));
			if (slot < 0) {
				return;
			}
			const auto value = ReadOr<std::uint32_t>(table.entries, slot * table.stride + 4, 0);
			const auto group = value & 0x3FFFFFFF;
			logger::Info("    combined value {:08X} -> group {:08X}, top bits {}", value, group, value >> 30);

			// formID -> ref for this cell.
			std::unordered_map<std::uint32_t, const void*> byID;
			const auto refs = ReadBSTArray(a_cell, TESObjectCELL::references);
			for (std::uint32_t i = 0; i < refs.size; ++i) {
				if (const void* ref = ReadPtr(refs.data, i * sizeof(void*))) {
					byID[FormID(ref)] = ref;
				}
			}

			std::uint32_t members = 0, counts[3]{}, notLoaded = 0;
			std::string   lines;
			for (std::uint32_t s = 0; s < table.capacity; ++s) {
				if (!table.Occupied(s)) {
					continue;
				}
				const auto id = ReadOr<std::uint32_t>(table.entries, s * table.stride, 0);
				const auto v = ReadOr<std::uint32_t>(table.entries, s * table.stride + 4, 0);
				if ((v & 0x3FFFFFFF) != group) {
					continue;
				}
				++members;
				const auto it = byID.find(id);
				if (it == byID.end()) {
					++notLoaded;
					continue;
				}
				const auto st = Get3DState(it->second);
				counts[static_cast<int>(st)]++;
				if (members <= 40) {
					const void* base = ReadPtr(it->second, TESObjectREFR::objectReference);
					lines += std::format("\n        {:08X} base {} top={} 3D={} flags={}{}", id, FormLabel(base), v >> 30, StateName(st),
						DecodeFormFlags(FormFlags(it->second)), it->second == a_ref ? "  <== scrapped" : "");
				}
			}
			logger::Info("    group {:08X}: {} members (no3D={} visible={} culled={} not-in-cell={}){}",
				group, members, counts[0], counts[1], counts[2], notLoaded, lines);
		}

		// Children of a node, two levels deep, so we can see where combined geometry hangs.
		void DumpNodeTree(const void* a_node, int a_depth, int a_maxDepth, int& a_lines)
		{
			if (!a_node || a_lines > 60) {
				return;
			}
			const auto* arr = static_cast<const std::byte*>(a_node) + NiNode::children;
			const void* data = ReadPtr(arr, NiTArray::data);
			const auto  capacity = ReadOr<std::uint16_t>(arr, NiTArray::capacity, 0);
			for (std::uint16_t i = 0; data && i < capacity && a_lines <= 60; ++i) {
				const void* child = ReadPtr(data, i * sizeof(void*));
				if (!child) {
					continue;
				}
				auto name = NodeName(child);
				logger::Info("      {}{} <{}> children={}", std::string(a_depth * 2, ' '),
					name.empty() ? std::string("(unnamed)") : name, RttiName(child), CountChildren(child));
				++a_lines;
				if (a_depth + 1 < a_maxDepth) {
					DumpNodeTree(child, a_depth + 1, a_maxDepth, a_lines);
				}
			}
		}

		// ---- Dumps -------------------------------------------------------------
		void DumpCell(const void* a_cell, const char* a_why, bool a_detailed)
		{
			if (!a_cell) {
				logger::Info("  cell: <none> ({})", a_why);
				return;
			}

			const auto flags = ReadOr<std::uint16_t>(a_cell, TESObjectCELL::cellFlags, 0);
			const bool interior = (flags & TESObjectCELL::kInterior) != 0;
			logger::Info("  CELL {} ({}) {} state={} worldspace={}",
				FormLabel(a_cell), a_why, interior ? "interior" : "exterior",
				ReadOr<std::uint8_t>(a_cell, TESObjectCELL::cellState, 0xFF),
				FormLabel(ReadPtr(a_cell, TESObjectCELL::worldSpace)));
			const void* visData = ReadPtr(a_cell, TESObjectCELL::visibilityData);
			logger::Info("    previs: rootVisibilityCell={:08X} visCalcDate={} preCombineDate={} visibilityData={} <{}>",
				ReadOr<std::uint32_t>(a_cell, TESObjectCELL::rootVisibilityCellID, 0),
				ReadOr<std::uint16_t>(a_cell, TESObjectCELL::visCalcDate, 0),
				ReadOr<std::uint16_t>(a_cell, TESObjectCELL::preCombineDate, 0),
				Hex(visData), visData ? RttiName(visData) : "");
			if (a_detailed && visData) {
				logger::Info("    visibilityData raw:{}", HexDump(visData, 0x60));
				for (std::size_t off = 0; off < 0x60; off += 8) {
					const void* p = ReadPtr(visData, off);
					auto        name = RttiName(p);
					if (!name.empty()) {
						logger::Info("      visibilityData+{:#x} -> {} <{}>", off, Hex(p), name);
					}
				}
			}

			const void* extra = ReadPtr(a_cell, TESObjectCELL::extraList);
			const void* combinedRefs = FindExtra(extra, ExtraType::kCellCombinedRefs);
			const void* previsRefs = FindExtra(extra, ExtraType::kCellPrevisRefs);
			if (a_detailed) {
				DescribeTable("CellCombinedRefs", combinedRefs);
				DescribeTable("CellPrevisRefs", previsRefs);
			} else {
				const auto c = ReadHashTable(combinedRefs);
				const auto p = ReadHashTable(previsRefs);
				logger::Info("    CellCombinedRefs used={} / CellPrevisRefs used={}", c.used, p.used);
			}

			const void* loaded = ReadPtr(a_cell, TESObjectCELL::loadedData);
			if (!loaded) {
				logger::Info("    loadedData: null (cell not loaded)");
			} else {
				const auto  preCombined = ReadBSTArray(loaded, LOADED_CELL_DATA::preCombined);
				const void* combinedObjects = ReadPtr(loaded, LOADED_CELL_DATA::combinedObjects);
				std::string childNames;
				const auto  childCount = CountChildren(combinedObjects, &childNames, 8);
				std::string preNames;
				for (std::uint32_t i = 0; i < preCombined.size && i < 8; ++i) {
					const void* node = ReadPtr(preCombined.data, i * sizeof(void*));
					auto        name = NodeName(node);
					preNames += std::format("{}{}", i ? ", " : "", name.empty() ? "(unnamed)" : name);
				}
				logger::Info("    loaded: preCombined[{}] = {}", preCombined.size, preNames.empty() ? "-" : preNames);
				logger::Info("    loaded: combinedObjects={} children={} [{}]", Hex(combinedObjects), childCount, childNames);
				logger::Info("    loaded: combinedStaticCollision={} combinedGeometry={} combinedGeometryTask={} portalGraph={}",
					Hex(ReadPtr(loaded, LOADED_CELL_DATA::combinedStaticCollision)),
					Hex(ReadPtr(loaded, LOADED_CELL_DATA::combinedGeometry)),
					Hex(ReadPtr(loaded, LOADED_CELL_DATA::combinedGeometryTask)),
					Hex(ReadPtr(loaded, LOADED_CELL_DATA::portalGraph)));
				logger::Info("    loaded: combinedObjectsAttached={} combinedObjectsRegistered={} refsFullyLoaded={}",
					ReadOr<std::uint32_t>(loaded, LOADED_CELL_DATA::combinedObjectsAttached, 0),
					ReadOr<bool>(loaded, LOADED_CELL_DATA::combinedObjectsRegistered, false),
					ReadOr<bool>(loaded, LOADED_CELL_DATA::refsFullyLoaded, false));
				if (a_detailed) {
					logger::Info("    LOADED_CELL_DATA raw +0xB0..+0x220 (layout check):{}",
						HexDump(static_cast<const std::byte*>(loaded) + 0xB0, 0x170));
					const void* cell3D = ReadPtr(loaded, LOADED_CELL_DATA::cell3D);
					logger::Info("    cell3D {} '{}' tree:", Hex(cell3D), NodeName(cell3D));
					int lines = 0;
					DumpNodeTree(cell3D, 0, 2, lines);
				}
			}

			// Reference census.
			const auto refs = ReadBSTArray(a_cell, TESObjectCELL::references);
			std::uint32_t total = 0, with3D = 0, staticNo3D = 0;
			for (std::uint32_t i = 0; i < refs.size; ++i) {
				const void* ref = ReadPtr(refs.data, i * sizeof(void*));
				if (!ref) {
					continue;
				}
				++total;
				if (Ref3D(ref)) {
					++with3D;
				} else if (IsStaticLike(FormType(ReadPtr(ref, TESObjectREFR::objectReference)))) {
					++staticNo3D;
				}
			}
			logger::Info("    refs: {} total, {} with own 3D, {} static-type refs WITHOUT own 3D (precombine candidates)",
				total, with3D, staticNo3D);

			if (!a_detailed) {
				return;
			}

			// List the candidates and check which of them the two tables know about.
			// If the candidates are (mostly) in CellCombinedRefs, that table is the
			// precombine membership list we need.
			const auto combinedTable = ReadHashTable(combinedRefs);
			const auto previsTable = ReadHashTable(previsRefs);

			// Census: 3D state of refs that ARE vs ARE NOT in CellCombinedRefs.
			// Tells us how the engine hides precombined refs (no 3D, or culled 3D).
			{
				std::uint32_t in[3]{}, out[3]{};
				for (std::uint32_t i = 0; i < refs.size; ++i) {
					const void* ref = ReadPtr(refs.data, i * sizeof(void*));
					if (!ref) {
						continue;
					}
					const auto st = static_cast<int>(Get3DState(ref));
					const bool member = FindInTable(combinedTable, 0, FormID(ref)) >= 0;
					(member ? in : out)[st]++;
				}
				logger::Info("    census IN CellCombinedRefs:     no3D={} visible={} culled={}", in[0], in[1], in[2]);
				logger::Info("    census NOT in CellCombinedRefs: no3D={} visible={} culled={}", out[0], out[1], out[2]);
			}

			std::uint32_t listed = 0, inCombined = 0, inPrevis = 0, plainInCombined = 0, plainChecked = 0;
			logger::Info("    precombine candidates (formID base type pos | inCombinedRefs inPrevisRefs):");
			for (std::uint32_t i = 0; i < refs.size; ++i) {
				const void* ref = ReadPtr(refs.data, i * sizeof(void*));
				if (!ref) {
					continue;
				}
				const void* base = ReadPtr(ref, TESObjectREFR::objectReference);
				const auto  ptr = reinterpret_cast<std::uint64_t>(ref);
				const auto  id = FormID(ref);
				if (Ref3D(ref) || !IsStaticLike(FormType(base))) {
					// Control group: a sample of ordinary refs, which should NOT be in the table.
					if (plainChecked < 200) {
						++plainChecked;
						if (FindInTable(combinedTable, ptr, id) >= 0) {
							++plainInCombined;
						}
					}
					continue;
				}
				const bool c = FindInTable(combinedTable, ptr, id) >= 0;
				const bool p = FindInTable(previsTable, ptr, id) >= 0;
				inCombined += c;
				inPrevis += p;
				if (listed < 150) {
					float pos[3]{};
					SafeReadRaw(static_cast<const std::byte*>(ref) + TESObjectREFR::location, pos, sizeof(pos));
					logger::Info("      {:08X} base {} ({:.0f}, {:.0f}, {:.0f}) | {} {}",
						id, FormLabel(base), pos[0], pos[1], pos[2], c ? "YES" : "no", p ? "YES" : "no");
					++listed;
				}
			}
			logger::Info("    candidates in CellCombinedRefs: {}/{}   in CellPrevisRefs: {}/{}",
				inCombined, staticNo3D, inPrevis, staticNo3D);
			logger::Info("    control: ordinary refs (with own 3D) in CellCombinedRefs: {}/{}", plainInCombined, plainChecked);
		}

		void SnapshotCell(const void* a_cell)
		{
			if (!a_cell) {
				return;
			}
			const auto cellID = FormID(a_cell);
			const auto refs = ReadBSTArray(a_cell, TESObjectCELL::references);

			std::scoped_lock lock{ g_lock };
			std::uint32_t    taken = 0;
			for (std::uint32_t i = 0; i < refs.size && taken < 50'000; ++i) {
				const void* ref = ReadPtr(refs.data, i * sizeof(void*));
				if (!ref) {
					continue;
				}
				const void* base = ReadPtr(ref, TESObjectREFR::objectReference);
				const void* obj3D = Ref3D(ref);
				g_snapshots[FormID(ref)] = RefSnapshot{
					FormID(base),
					FormType(base),
					obj3D != nullptr,
					Get3DState(ref) == State3D::kCulled,
					obj3D ? ParentChain(obj3D) : std::string{}
				};
				++taken;
			}
			g_snappedCells.insert(cellID);
			logger::Info("  snapshot: stored {} refs of cell {:08X}", taken, cellID);
		}

		// ---- The fix: per-cell previs off ------------------------------------------
		// Clearing TESObjectCELL::visibilityData (the cell's loaded previs data:
		// an archive reader plus BSMultiBoundNodes) stops the renderer from culling
		// with stale previs in that cell. Probe 0.5 confirmed it fixes the flicker.
		// The old object is not freed, since renderer threads may still hold it.
		const void* LookupForm(std::uint32_t a_formID)
		{
			static const std::uintptr_t allFormsGlobal = kAllForms.Address();
			const void* map = allFormsGlobal ? ReadPtr(reinterpret_cast<const void*>(allFormsGlobal), 0) : nullptr;
			if (!map) {
				return nullptr;
			}
			const auto  capacity = ReadOr<std::uint32_t>(map, 0x0C, 0);
			const auto  sentinel = ReadPtr(map, 0x18);
			const void* entries = ReadPtr(map, 0x28);
			if (!entries || capacity == 0 || (capacity & (capacity - 1)) != 0) {
				return nullptr;
			}
			constexpr std::size_t kStride = 0x18;
			const void* entry = static_cast<const std::byte*>(entries) + (BSCRC32(a_formID) & (capacity - 1)) * kStride;
			if (!ReadPtr(entry, 0x10)) {
				return nullptr;  // empty slot
			}
			for (int guard = 0; entry && entry != sentinel && guard < 64; ++guard) {
				if (ReadOr<std::uint32_t>(entry, 0, 0) == a_formID) {
					const void* form = ReadPtr(entry, 8);
					return form && FormID(form) == a_formID ? form : nullptr;
				}
				entry = ReadPtr(entry, 0x10);
			}
			return nullptr;
		}

		bool ClearPrevis(const void* a_cell, const char* a_why)
		{
			if (FormType(a_cell) != kFormTypeCELL) {
				return false;  // never write into anything that is not a live cell
			}
			const void* old = ReadPtr(a_cell, TESObjectCELL::visibilityData);
			if (!old) {
				return false;
			}
			auto*       slot = const_cast<std::byte*>(static_cast<const std::byte*>(a_cell)) + TESObjectCELL::visibilityData;
			const void* null = nullptr;
			const bool  ok = SafeWriteRaw(slot, &null, sizeof(null));
			const bool  routine = std::strcmp(a_why, "re-applied after cell load") == 0;
			if (!ok || !routine || Cfg().verbose) {
				logger::Info("FIX: previs OFF for cell {:08X} ({}){}", FormID(a_cell), a_why, ok ? "" : " - WRITE FAILED");
			}
			return ok;
		}

		void MarkCell(const void* a_cell, const char* a_why, std::uint32_t a_flags = 0)
		{
			if (!a_cell || FormType(a_cell) != kFormTypeCELL) {
				return;
			}
			{
				std::scoped_lock lock{ g_lock };
				auto& flags = g_markedCells[FormID(a_cell)];
				flags |= a_flags;
				g_revalidated.insert(FormID(a_cell));  // just evaluated; no need to re-check this session
			}
			if (!ClearPrevis(a_cell, a_why)) {
				logger::Info("FIX: cell {:08X} marked ({}); it has no previs loaded right now", FormID(a_cell), a_why);
			}
		}

		bool IsInterior(const void* a_cell)
		{
			return (ReadOr<std::uint16_t>(a_cell, TESObjectCELL::cellFlags, 0) & TESObjectCELL::kInterior) != 0;
		}

		// False for interior cells when bIncludeInteriors=0 (they are left completely alone).
		bool CellAllowed(const void* a_cell)
		{
			return Cfg().includeInteriors || !IsInterior(a_cell);
		}

		void HandleScrap(const void* a_ref)
		{
			const void* cell = ReadPtr(a_ref, TESObjectREFR::parentCell);
			if (!cell || Cfg().scrapMode <= 0) {
				return;
			}
			if (!CellAllowed(cell)) {
				logger::Info("FIX: interior cell {:08X} left alone (bIncludeInteriors=0)", FormID(cell));
				return;
			}
			const void* cellExtra = ReadPtr(cell, TESObjectCELL::extraList);
			const auto  table = ReadHashTable(FindExtra(cellExtra, ExtraType::kCellCombinedRefs));
			const bool  precombined = FindInTable(table, 0, FormID(a_ref)) >= 0;
			const bool  staticLike = IsStaticLike(FormType(ReadPtr(a_ref, TESObjectREFR::objectReference)));

			if (precombined || (Cfg().scrapMode >= 2 && staticLike)) {
				LiftExclusion(FormID(cell));
			}
			if (precombined) {
				MarkCell(cell, "scrapped a precombined object");
			} else if (Cfg().scrapMode >= 2 && staticLike) {
				// Sticky: nothing in the cell's precombine data shows this damage, so a
				// re-check (or a previs patch) can't tell whether it's still needed.
				MarkCell(cell, "scrapped a building/static object", kCellSticky);
			} else if (Cfg().verbose) {
				logger::Info("FIX: scrapped object is not precombined or static; previs left alone");
			}
		}

		// A cell's precombines are broken if a ref listed in CellCombinedRefs is
		// disabled or deleted (scrapped earlier, or removed by a mod).
		// A cell's precombines are broken if a ref listed in CellCombinedRefs has been
		// removed. Deliberately conservative to avoid false positives:
		//  - refs with an enable parent are skipped (quest/script-controlled objects
		//    that the game turns on and off on purpose);
		//  - "deleted" always counts (scrapped objects end up deleted, as do refs a
		//    mod removed);
		//  - merely "disabled" only counts when a_countDisabled is true (settlement
		//    cells, where a disabled precombined object is almost always a scrap from
		//    this session that hasn't been saved as deleted yet). Elsewhere it may be
		//    a temporarily disabled object.
		bool IsBrokenCell(const void* a_cell, bool a_countDisabled, std::uint32_t& a_brokenRef)
		{
			const void* cellExtra = ReadPtr(a_cell, TESObjectCELL::extraList);
			const auto  table = ReadHashTable(FindExtra(cellExtra, ExtraType::kCellCombinedRefs));
			if (!table.Valid() || table.stride != 0x10) {
				return false;
			}
			std::unordered_set<std::uint32_t> members;
			members.reserve(table.used);
			for (std::uint32_t s = 0; s < table.capacity; ++s) {
				if (table.Occupied(s)) {
					members.insert(ReadOr<std::uint32_t>(table.entries, s * table.stride, 0));
				}
			}
			const auto refs = ReadBSTArray(a_cell, TESObjectCELL::references);
			for (std::uint32_t i = 0; i < refs.size; ++i) {
				const void* ref = ReadPtr(refs.data, i * sizeof(void*));
				if (!ref) {
					continue;
				}
				const auto flags = FormFlags(ref);
				const bool removed = (flags & TESForm::kDeleted) ||
				                     (a_countDisabled && (flags & TESForm::kInitiallyDisabled));
				if (!removed || !members.contains(FormID(ref))) {
					continue;
				}
				if (FindExtra(ReadPtr(ref, TESObjectREFR::extraList), ExtraType::kEnableStateParent)) {
					continue;  // controlled by an enable parent (quest/script); not damage
				}
				a_brokenRef = FormID(ref);
				return true;
			}
			return false;
		}

		// a_visit(cell, gridX, gridY); grid position is -1/-1 for interiors and the
		// Old-Gen player-cell fallback.
		void VisitLoadedCells(const std::function<void(const void*, int, int)>& a_visit)
		{
			static const std::uintptr_t tesGlobal = kTESSingleton.Address();
			if (!tesGlobal) {
				// No loaded-cell list on this version: fall back to the player's current cell.
				static const std::uintptr_t playerGlobal = kPlayerSingleton.Address();
				const void* player = playerGlobal ? ReadPtr(reinterpret_cast<const void*>(playerGlobal), 0) : nullptr;
				const void* cell = ReadPtr(player, TESObjectREFR::parentCell);
				if (cell && FormType(cell) == kFormTypeCELL) {
					a_visit(cell, -1, -1);
				}
				return;
			}
			const void* tes = ReadPtr(reinterpret_cast<const void*>(tesGlobal), 0);
			if (!tes) {
				return;
			}
			const void* grid = ReadPtr(tes, TES::gridCells);
			const auto  dim = ReadOr<std::uint32_t>(grid, GridCellArray::dimension, 0);
			const void* cells = ReadPtr(grid, GridCellArray::cells);
			if (cells && dim > 0 && dim <= 16) {
				for (std::uint32_t i = 0; i < dim * dim; ++i) {
					const void* cell = ReadPtr(cells, i * sizeof(void*));
					if (cell && FormType(cell) == kFormTypeCELL) {
						a_visit(cell, static_cast<int>(i % dim), static_cast<int>(i / dim));
					}
				}
			}
			const void* interior = ReadPtr(tes, TES::interiorCell);
			if (interior && FormType(interior) == kFormTypeCELL) {
				a_visit(interior, -1, -1);
			}
		}

		// Does this cell contain a workbench? Workshop references carry
		// Workshop::ExtraData (extra type 0xBF). Cached per cell form ID.
		std::unordered_map<std::uint32_t, bool> g_workshopCache;

		bool CellHasWorkshop(const void* a_cell)
		{
			const auto id = FormID(a_cell);
			if (const auto it = g_workshopCache.find(id); it != g_workshopCache.end()) {
				return it->second;
			}
			bool       found = false;
			const auto refs = ReadBSTArray(a_cell, TESObjectCELL::references);
			for (std::uint32_t i = 0; i < refs.size && !found; ++i) {
				const void* ref = ReadPtr(refs.data, i * sizeof(void*));
				found = ref && FindExtra(ReadPtr(ref, TESObjectREFR::extraList), ExtraType::kWorkshop);
			}
			// Only cache once the cell's refs are fully loaded, so a half-loaded cell is re-checked.
			const void* loaded = ReadPtr(a_cell, TESObjectCELL::loadedData);
			if (ReadOr<bool>(loaded, LOADED_CELL_DATA::refsFullyLoaded, false)) {
				g_workshopCache[id] = found;
			}
			return found;
		}

		struct LoadedCell
		{
			const void* cell;
			int         x;
			int         y;
		};

		// Settlement cell: has a workbench, or is within settlementRadius grid cells of one.
		bool IsSettlementCell(const LoadedCell& a_cell, const std::vector<LoadedCell>& a_loaded)
		{
			if (CellHasWorkshop(a_cell.cell)) {
				return true;
			}
			if (a_cell.x < 0) {
				return false;  // interior without a workbench, or no grid position known
			}
			for (const auto& other : a_loaded) {
				if (other.x < 0 || other.cell == a_cell.cell) {
					continue;
				}
				const int dist = std::max(std::abs(other.x - a_cell.x), std::abs(other.y - a_cell.y));
				if (dist <= Cfg().settlementRadius && CellHasWorkshop(other.cell)) {
					return true;
				}
			}
			return false;
		}

		void DumpRef(const void* a_ref, const char* a_what)
		{
			const void* base = ReadPtr(a_ref, TESObjectREFR::objectReference);
			const void* cell = ReadPtr(a_ref, TESObjectREFR::parentCell);
			float       pos[3]{};
			SafeReadRaw(static_cast<const std::byte*>(a_ref) + TESObjectREFR::location, pos, sizeof(pos));

			logger::Info("{} ref {} base {} flags {} pos ({:.0f}, {:.0f}, {:.0f})",
				a_what, FormLabel(a_ref), FormLabel(base), DecodeFormFlags(FormFlags(a_ref)), pos[0], pos[1], pos[2]);

			if ((FormID(a_ref) >> 24) == 0xFF) {
				logger::Info("  note: FF-prefixed = created in-game (player-built or spawned); cannot be part of a precombine");
			}

			const void* obj3D = Ref3D(a_ref);
			logger::Info("  3D now: {} {} nodeFlags={:#x}", Hex(obj3D), obj3D ? ParentChain(obj3D) : "",
				ReadOr<std::uint64_t>(obj3D, NiAVObject::flags, 0));

			{
				std::scoped_lock lock{ g_lock };
				const auto       it = g_snapshots.find(FormID(a_ref));
				if (it != g_snapshots.end()) {
					logger::Info("  before (workshop entry): had own 3D={}{} attached at: {}",
						it->second.had3D ? "yes" : "NO", it->second.culled ? " (CULLED)" : "", it->second.had3D ? it->second.chain : "-");
					if (!it->second.had3D && IsStaticLike(it->second.baseType)) {
						logger::Info("  >>> LIKELY PRECOMBINED: static-type ref with no 3D of its own before scrapping");
					}
				} else if (cell && g_snappedCells.contains(FormID(cell))) {
					logger::Info("  before: not in snapshot (created after workshop entry?)");
				} else {
					logger::Info("  before: no snapshot for this cell (only the workshop's own cell is snapshotted)");
				}
			}

			const void* refExtra = ReadPtr(a_ref, TESObjectREFR::extraList);
			logger::Info("  ref extra types present:{}", [&] {
				std::string types;
				const void* iter = ReadPtr(refExtra, ExtraDataList::head);
				for (int guard = 0; iter && guard < 64; ++guard) {
					types += std::format(" {:02X}", ReadOr<std::uint8_t>(iter, BSExtraData::type, 0));
					iter = ReadPtr(iter, BSExtraData::next);
				}
				return types.empty() ? std::string(" (none)") : types;
			}());

			if (cell) {
				const void* cellExtra = ReadPtr(cell, TESObjectCELL::extraList);
				FindRefInTable("CellCombinedRefs", FindExtra(cellExtra, ExtraType::kCellCombinedRefs), a_ref);
				FindRefInTable("CellPrevisRefs", FindExtra(cellExtra, ExtraType::kCellPrevisRefs), a_ref);
				DumpCombinedGroup(cell, a_ref);
			}
			DumpCell(cell, "ref's cell, after event", false);
		}

		// ---- Event sinks -------------------------------------------------------
		class DestroyedSink final : public BSTEventSink<ItemDestroyedEvent>
		{
		public:
			BSEventNotifyControl ProcessEvent(const ItemDestroyedEvent& a_event, void*) override
			{
				if (Cfg().verbose) {
					logger::Info("==================================================================");
					DumpRef(a_event.objectDestroyed, "SCRAPPED");
					logger::Info("  workshop: {}", FormLabel(a_event.workshop));
				} else {
					logger::Info("SCRAPPED {} base {}", FormLabel(a_event.objectDestroyed),
						FormLabel(ReadPtr(a_event.objectDestroyed, TESObjectREFR::objectReference)));
				}
				if (const void* wsCell = ReadPtr(a_event.workshop, TESObjectREFR::parentCell)) {
					g_workshopCache[FormID(wsCell)] = true;
				}
				HandleScrap(a_event.objectDestroyed);
				return BSEventNotifyControl::kContinue;
			}
		};

		class PlacedSink final : public BSTEventSink<ItemPlacedEvent>
		{
		public:
			BSEventNotifyControl ProcessEvent(const ItemPlacedEvent& a_event, void*) override
			{
				const void* ref = a_event.placedItem;
				logger::Info("PLACED ref {} base {} in cell {}",
					FormLabel(ref), FormLabel(ReadPtr(ref, TESObjectREFR::objectReference)),
					FormLabel(ReadPtr(ref, TESObjectREFR::parentCell)));
				return BSEventNotifyControl::kContinue;
			}
		};

		class ModeSink final : public BSTEventSink<WorkshopModeEvent>
		{
		public:
			BSEventNotifyControl ProcessEvent(const WorkshopModeEvent& a_event, void*) override
			{
				logger::Info("==================================================================");
				logger::Info("WORKSHOP MODE {} workshop {} (has workshop extra data: {})", a_event.start ? "ENTER" : "EXIT",
					FormLabel(a_event.workshop),
					FindExtra(ReadPtr(a_event.workshop, TESObjectREFR::extraList), ExtraType::kWorkshop) ? "yes" : "NO");
				if (a_event.start) {
					const void* cell = ReadPtr(a_event.workshop, TESObjectREFR::parentCell);
					if (cell) {
						g_workshopCache[FormID(cell)] = true;  // settlement anchor, even without workshop extra data
					}
					if (Cfg().verbose) {
						DumpCell(cell, "workshop's cell", true);
						SnapshotCell(cell);
					}
				}
				return BSEventNotifyControl::kContinue;
			}
		};

		DestroyedSink g_destroyedSink;
		PlacedSink    g_placedSink;
		ModeSink      g_modeSink;

		template <class Sink>
		bool Register(const char* a_name, IDPair a_id, Sink* a_sink)
		{
			const auto& db = addrlib::Get();
			const auto  addr = db.Address(a_id.og, a_id.ng);
			if (!addr) {
				logger::Info("ERROR: {} not found in Address Library (id {})", a_name, db.IsNextGen() ? a_id.ng : a_id.og);
				return false;
			}
			using func_t = void (*)(void*);
			reinterpret_cast<func_t>(addr)(a_sink);
			logger::Info("registered {} (offset {:#x})", a_name, addr - db.Base());
			return true;
		}
	}

	void RequestMarkCurrentCell()
	{
		g_request = static_cast<int>(Request::kMarkCurrent);
	}

	void RequestUnmarkCurrentCell()
	{
		g_request = static_cast<int>(Request::kUnmarkCurrent);
	}

	CurrentCellInfo GetCurrentCellInfo()
	{
		CurrentCellInfo info;
		const void*     cell = PlayerCell();
		if (!cell) {
			return info;
		}
		info.formID = FormID(cell);
		info.interior = IsInterior(cell);
		std::scoped_lock lock{ g_lock };
		if (const auto it = g_markedCells.find(info.formID); it != g_markedCells.end()) {
			info.marked = true;
			info.manual = (it->second & kCellManual) != 0;
			info.sticky = (it->second & kCellSticky) != 0;
		}
		info.excluded = g_excludedCells.contains(info.formID);
		return info;
	}

	void OnFrame()
	{
		static std::uint32_t frame = 0;
		++frame;

		// Menu buttons: mark or unmark the cell the player is in.
		if (const auto request = static_cast<Request>(g_request.exchange(static_cast<int>(Request::kNone)));
			request != Request::kNone) {
			if (const void* cell = PlayerCell()) {
				const auto id = FormID(cell);
				if (request == Request::kMarkCurrent) {
					LiftExclusion(id);
					MarkCell(cell, "marked manually", kCellSticky | kCellManual);
				} else {
					{
						std::scoped_lock lock{ g_lock };
						g_markedCells.erase(id);
						g_excludedCells.insert(id);
					}
					logger::Info("FIX: cell {:08X} removed from the list and excluded from auto-detection; its previs "
								 "comes back from its next load", id);
				}
			}
		}

		std::unordered_map<std::uint32_t, std::uint32_t> marked;
		std::unordered_set<std::uint32_t>                revalidated;
		{
			std::scoped_lock lock{ g_lock };
			marked = g_markedCells;
			revalidated = g_revalidated;
		}

		std::vector<LoadedCell> loadedCells;
		VisitLoadedCells([&](const void* a_cell, int a_x, int a_y) {
			loadedCells.push_back({ a_cell, a_x, a_y });
		});
		const auto inSettlement = [&](const void* a_cell) {
			for (const auto& entry : loadedCells) {
				if (entry.cell == a_cell) {
					return IsSettlementCell(entry, loadedCells);
				}
			}
			return IsSettlementCell({ a_cell, -1, -1 }, loadedCells);
		};

		// Keep previs off in marked cells: the game reloads it when a cell reloads.
		// Look each cell up fresh every time; cells can be destroyed and recreated.
		for (auto it = marked.begin(); it != marked.end();) {
			const auto [id, flags] = *it;
			const void* cell = LookupForm(id);
			if (!cell || !CellAllowed(cell)) {  // interiors excluded: keep listed, but don't touch
				++it;
				continue;
			}

			// Once per session, re-check non-sticky cells after their refs load. If the
			// cell is no longer broken (e.g. a previs patch regenerated its data), take
			// it off the list; the game's previs is used from its next load on.
			const void* loaded = ReadPtr(cell, TESObjectCELL::loadedData);
			if (!(flags & kCellSticky) && !revalidated.contains(id) && loaded &&
				ReadOr<bool>(loaded, LOADED_CELL_DATA::refsFullyLoaded, false)) {
				std::uint32_t brokenRef = 0;
				const bool    stillBroken = IsBrokenCell(cell, inSettlement(cell), brokenRef);
				{
					std::scoped_lock lock{ g_lock };
					g_revalidated.insert(id);
					if (!stillBroken) {
						g_markedCells.erase(id);
					}
				}
				if (!stillBroken) {
					logger::Info("FIX: cell {:08X} is no longer broken (previs patch installed?); its previs "
								 "comes back from the next time it loads", id);
					it = marked.erase(it);
					continue;
				}
			}

			ClearPrevis(cell, "re-applied after cell load");
			++it;
		}

		for (const auto& entry : loadedCells) {
			const void* cell = entry.cell;
			if (!CellAllowed(cell)) {
				continue;
			}
			if (marked.contains(FormID(cell))) {
				ClearPrevis(cell, "re-applied after cell load");
				continue;
			}

			// Auto-detect cells broken before this plugin was installed. Check each
			// cell once per session, after its refs have finished loading.
			if (!AutoDetectActive() || frame % 30 != 0) {
				continue;
			}
			const void* loaded = ReadPtr(cell, TESObjectCELL::loadedData);
			if (!loaded || !ReadOr<bool>(loaded, LOADED_CELL_DATA::refsFullyLoaded, false) ||
				!ReadPtr(cell, TESObjectCELL::visibilityData)) {
				continue;
			}
			{
				std::scoped_lock lock{ g_lock };
				if (g_checkedCells.contains(cell) || g_excludedCells.contains(FormID(cell))) {
					continue;
				}
			}
			// Settlements only: skip (but re-check later, a workbench may load in range).
			if (Cfg().settlementsOnly && !IsSettlementCell(entry, loadedCells)) {
				continue;
			}
			{
				std::scoped_lock lock{ g_lock };
				g_checkedCells.insert(cell);
			}
			std::uint32_t brokenRef = 0;
			if (IsBrokenCell(cell, inSettlement(cell), brokenRef)) {
				const auto why = std::format("auto-detected{}: precombined ref {:08X} is disabled/deleted",
					Cfg().settlementsOnly ? " in settlement" : "", brokenRef);
				MarkCell(cell, why.c_str());
			}
		}
	}

	namespace
	{
		std::atomic<bool> g_guardianDetected{ false };
	}

	void SetGuardianDetected(bool a_detected)
	{
		g_guardianDetected = a_detected;
	}

	bool IsGuardianDetected()
	{
		return g_guardianDetected;
	}

	bool AutoDetectActive()
	{
		const auto config = Cfg();
		return config.autoDetect && !(config.respectGuardian && g_guardianDetected);
	}

	Config GetConfig()
	{
		return Cfg();
	}

	void SetConfig(const Config& a_config)
	{
		{
			std::scoped_lock lock{ g_configLock };
			g_config = a_config;
		}
		logger::Info("config: scrapMode={} autoDetect={} settlementsOnly={} settlementRadius={} includeInteriors={} respectGuardian={} verbose={}",
			a_config.scrapMode, a_config.autoDetect, a_config.settlementsOnly, a_config.settlementRadius,
			a_config.includeInteriors, a_config.respectGuardian, a_config.verbose);
		if (a_config.autoDetect && a_config.respectGuardian && g_guardianDetected) {
			logger::Info("Precombine and Previs Guardian is installed: auto-detection paused (scrapping is still handled). "
						 "Set bRespectGuardian=0 to override.");
		}
		// Re-evaluate loaded cells under the new settings.
		std::scoped_lock lock{ g_lock };
		g_checkedCells.clear();
	}

	std::size_t ForgetAllCells()
	{
		std::scoped_lock lock{ g_lock };
		const auto       count = g_markedCells.size();
		g_markedCells.clear();
		g_revalidated.clear();
		g_checkedCells.clear();
		logger::Info("forgot {} fixed cell(s); their previs comes back the next time each cell loads", count);
		return count;
	}

	std::vector<MarkedCell> GetMarkedCells()
	{
		std::scoped_lock        lock{ g_lock };
		std::vector<MarkedCell> cells;
		cells.reserve(g_markedCells.size());
		for (const auto& [id, flags] : g_markedCells) {
			cells.push_back({ id, (flags & kCellSticky) != 0, (flags & kCellManual) != 0 });
		}
		return cells;
	}

	void AddMarkedCells(const std::vector<MarkedCell>& a_cells)
	{
		std::scoped_lock lock{ g_lock };
		for (const auto& cell : a_cells) {
			g_markedCells[cell.formID] |= (cell.sticky ? kCellSticky : 0u) | (cell.manual ? kCellManual : 0u);
		}
	}

	std::vector<std::uint32_t> GetMarkedCellIDs()
	{
		std::scoped_lock         lock{ g_lock };
		std::vector<std::uint32_t> ids;
		ids.reserve(g_markedCells.size());
		for (const auto& entry : g_markedCells) {
			ids.push_back(entry.first);
		}
		return ids;
	}

	void AddMarkedCellIDs(const std::vector<std::uint32_t>& a_ids)
	{
		std::scoped_lock lock{ g_lock };
		for (const auto id : a_ids) {
			g_markedCells.try_emplace(id, 0u);
		}
	}

	void Revert()
	{
		std::scoped_lock lock{ g_lock };
		g_markedCells.clear();
		g_revalidated.clear();
		g_excludedCells.clear();
		g_checkedCells.clear();
		g_workshopCache.clear();
	}

	std::vector<std::uint32_t> GetExcludedCellIDs()
	{
		std::scoped_lock lock{ g_lock };
		return { g_excludedCells.begin(), g_excludedCells.end() };
	}

	void AddExcludedCellIDs(const std::vector<std::uint32_t>& a_ids)
	{
		std::scoped_lock lock{ g_lock };
		g_excludedCells.insert(a_ids.begin(), a_ids.end());
	}

	void AllowCell(std::uint32_t a_cellID)
	{
		LiftExclusion(a_cellID);
	}

	bool Install(const Config& a_config)
	{
		SetConfig(a_config);
		logger::Info("game lookups: player={} formTable={} loadedCells={}",
			kPlayerSingleton.Address() ? "ok" : "MISSING", kAllForms.Address() ? "ok" : "MISSING",
			kTESSingleton.Address() ? "ok" : "MISSING");
		if (!kTESSingleton.Address()) {
			logger::Info("note: loaded-cell list not available on this game version; auto-detection only checks the cell you are in");
		}
		bool ok = true;
		ok &= Register("Workshop::RegisterForItemDestroyed", kRegisterForItemDestroyed, &g_destroyedSink);
		ok &= Register("Workshop::RegisterForItemPlaced", kRegisterForItemPlaced, &g_placedSink);
		ok &= Register("Workshop::RegisterForWorkshopModeEvent", kRegisterForWorkshopModeEvent, &g_modeSink);
		return ok;
	}
}
