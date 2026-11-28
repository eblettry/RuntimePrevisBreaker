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
#include <cstring>
#include <format>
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
			std::string   chain;
		};

		std::mutex                                     g_lock;
		std::unordered_map<std::uint32_t, RefSnapshot> g_snapshots;     // ref formID -> state
		std::unordered_set<std::uint32_t>              g_snappedCells;  // cell formIDs

		// ---- Searching the combined/previs extra data -------------------------
		// We don't know these structures yet. Treat the bytes after the BSExtraData
		// header as possible arrays and look for the scrapped reference (by pointer
		// or by form ID). Any hit tells us where the engine records membership.
		void ScanExtraForRef(const char* a_label, const void* a_extra, const void* a_ref)
		{
			if (!a_extra) {
				return;
			}
			const auto refID = FormID(a_ref);
			const auto refPtr = reinterpret_cast<std::uintptr_t>(a_ref);

			for (std::size_t off = 0x18; off <= 0x40; off += 8) {
				const auto view = ReadBSTArray(a_extra, off);
				if (!view.data || view.size == 0) {
					continue;
				}
				// Element size is unknown, so assume up to 16 bytes each and scan every 4 bytes.
				const std::size_t limit = std::min<std::size_t>(std::size_t{ view.size } * 0x10, 0x40000);
				for (std::size_t pos = 0; pos + 4 <= limit; pos += 4) {
					std::uint64_t q = 0;
					std::uint32_t d = 0;
					if (pos % 8 == 0 && pos + 8 <= limit && SafeRead(view.data, pos, q) && q == refPtr) {
						logger::Info("    {}: ref POINTER found (array guess @+{:#x}, size {}, byte {:#x})", a_label, off, view.size, pos);
						return;
					}
					if (SafeRead(view.data, pos, d) && d == refID) {
						logger::Info("    {}: ref FORMID found (array guess @+{:#x}, size {}, byte {:#x})", a_label, off, view.size, pos);
						return;
					}
				}
			}
			logger::Info("    {}: ref not found in any array-shaped field", a_label);
		}

		// ---- Dumps -------------------------------------------------------------
		void DumpCell(const void* a_cell, const char* a_why)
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
			logger::Info("    previs: rootVisibilityCell={:08X} visCalcDate={} preCombineDate={} visibilityData={}",
				ReadOr<std::uint32_t>(a_cell, TESObjectCELL::rootVisibilityCellID, 0),
				ReadOr<std::uint16_t>(a_cell, TESObjectCELL::visCalcDate, 0),
				ReadOr<std::uint16_t>(a_cell, TESObjectCELL::preCombineDate, 0),
				Hex(ReadPtr(a_cell, TESObjectCELL::visibilityData)));

			const void* extra = ReadPtr(a_cell, TESObjectCELL::extraList);
			const void* combinedRefs = FindExtra(extra, ExtraType::kCellCombinedRefs);
			const void* previsRefs = FindExtra(extra, ExtraType::kCellPrevisRefs);
			logger::Info("    extra CellCombinedRefs={} {}", Hex(combinedRefs), combinedRefs ? HexDump(combinedRefs, 0x40) : "");
			logger::Info("    extra CellPrevisRefs={} {}", Hex(previsRefs), previsRefs ? HexDump(previsRefs, 0x40) : "");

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
					obj3D ? ParentChain(obj3D) : std::string{}
				};
				++taken;
			}
			g_snappedCells.insert(cellID);
			logger::Info("  snapshot: stored {} refs of cell {:08X}", taken, cellID);
		}

		void DumpRef(const void* a_ref, const char* a_what)
		{
			const void* base = ReadPtr(a_ref, TESObjectREFR::objectReference);
			const void* cell = ReadPtr(a_ref, TESObjectREFR::parentCell);
			float       pos[3]{};
			SafeReadRaw(static_cast<const std::byte*>(a_ref) + TESObjectREFR::location, pos, sizeof(pos));

			logger::Info("{} ref {} base {} flags {} pos ({:.0f}, {:.0f}, {:.0f})",
				a_what, FormLabel(a_ref), FormLabel(base), DecodeFormFlags(FormFlags(a_ref)), pos[0], pos[1], pos[2]);

			const void* obj3D = Ref3D(a_ref);
			logger::Info("  3D now: {} {}", Hex(obj3D), obj3D ? ParentChain(obj3D) : "");

			{
				std::scoped_lock lock{ g_lock };
				const auto       it = g_snapshots.find(FormID(a_ref));
				if (it != g_snapshots.end()) {
					logger::Info("  before (workshop entry): had own 3D={} attached at: {}",
						it->second.had3D ? "yes" : "NO", it->second.had3D ? it->second.chain : "-");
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
				ScanExtraForRef("CellCombinedRefs", FindExtra(cellExtra, ExtraType::kCellCombinedRefs), a_ref);
				ScanExtraForRef("CellPrevisRefs", FindExtra(cellExtra, ExtraType::kCellPrevisRefs), a_ref);
			}
			DumpCell(cell, "ref's cell, after event");
		}

		// ---- Event sinks -------------------------------------------------------
		class DestroyedSink final : public BSTEventSink<ItemDestroyedEvent>
		{
		public:
			BSEventNotifyControl ProcessEvent(const ItemDestroyedEvent& a_event, void*) override
			{
				logger::Info("==================================================================");
				DumpRef(a_event.objectDestroyed, "SCRAPPED");
				logger::Info("  workshop: {}", FormLabel(a_event.workshop));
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
				logger::Info("WORKSHOP MODE {} workshop {}", a_event.start ? "ENTER" : "EXIT", FormLabel(a_event.workshop));
				if (a_event.start) {
					const void* cell = ReadPtr(a_event.workshop, TESObjectREFR::parentCell);
					DumpCell(cell, "workshop's cell");
					SnapshotCell(cell);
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

	bool Install()
	{
		bool ok = true;
		ok &= Register("Workshop::RegisterForItemDestroyed", kRegisterForItemDestroyed, &g_destroyedSink);
		ok &= Register("Workshop::RegisterForItemPlaced", kRegisterForItemPlaced, &g_placedSink);
		ok &= Register("Workshop::RegisterForWorkshopModeEvent", kRegisterForWorkshopModeEvent, &g_modeSink);
		return ok;
	}
}
