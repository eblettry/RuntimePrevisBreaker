// Minimal, read-only view of the Fallout 4 engine structures this probe needs.
//
// Offsets come from CommonLibF4 (alandtse/CommonLibF4 for Old-Gen, libxse/commonlibf4
// for Next-Gen/Anniversary). Every structure used here has the same layout in both,
// which is what lets one DLL work on every flat (non-VR) runtime.
//
// Nothing here writes to game memory. Every read goes through SafeRead(), which
// catches access violations, so a wrong guess produces "<unreadable>" in the log
// instead of a crash.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace game
{
	// Reads a_size bytes from a_src. Returns false (and leaves a_dst untouched)
	// if the memory is not readable.
	bool SafeReadRaw(const void* a_src, void* a_dst, std::size_t a_size) noexcept;

	template <class T>
	bool SafeRead(const void* a_base, std::size_t a_offset, T& a_out) noexcept
	{
		if (!a_base) {
			return false;
		}
		return SafeReadRaw(static_cast<const std::byte*>(a_base) + a_offset, &a_out, sizeof(T));
	}

	template <class T>
	T ReadOr(const void* a_base, std::size_t a_offset, T a_default) noexcept
	{
		T value{};
		return SafeRead(a_base, a_offset, value) ? value : a_default;
	}

	inline const void* ReadPtr(const void* a_base, std::size_t a_offset) noexcept
	{
		return ReadOr<const void*>(a_base, a_offset, nullptr);
	}

	// ---- TESForm (sizeof 0x20) ------------------------------------------
	namespace TESForm
	{
		constexpr std::size_t formFlags = 0x10;  // u32
		constexpr std::size_t formID = 0x14;     // u32
		constexpr std::size_t formType = 0x1A;   // u8

		constexpr std::uint32_t kDeleted = 1u << 5;
		constexpr std::uint32_t kPersistent = 1u << 10;
		constexpr std::uint32_t kInitiallyDisabled = 1u << 11;
		constexpr std::uint32_t kIgnored = 1u << 12;
	}

	// ---- TESObjectREFR --------------------------------------------------
	namespace TESObjectREFR
	{
		constexpr std::size_t parentCell = 0xB8;       // TESObjectCELL*
		constexpr std::size_t location = 0xD0;         // NiPoint3 (OBJ_REFR @ C0 + 0x10)
		constexpr std::size_t objectReference = 0xE0;  // TESBoundObject* (OBJ_REFR @ C0 + 0x20)
		constexpr std::size_t loadedData = 0xF0;       // LOADED_REF_DATA*
		constexpr std::size_t extraList = 0x100;       // ExtraDataList*
	}

	namespace LOADED_REF_DATA
	{
		constexpr std::size_t data3D = 0x08;  // NiAVObject*
	}

	// ---- TESObjectCELL (sizeof 0xF0) ------------------------------------
	namespace TESObjectCELL
	{
		constexpr std::size_t cellFlags = 0x40;             // u16, bit0 = interior
		constexpr std::size_t cellState = 0x44;             // u8
		constexpr std::size_t extraList = 0x48;             // ExtraDataList*
		constexpr std::size_t references = 0x70;            // BSTArray<NiPointer<TESObjectREFR>>
		constexpr std::size_t worldSpace = 0xC8;            // TESWorldSpace*
		constexpr std::size_t loadedData = 0xD0;            // LOADED_CELL_DATA*
		constexpr std::size_t visibilityData = 0xE0;        // void* (unknown)
		constexpr std::size_t rootVisibilityCellID = 0xE8;  // u32
		constexpr std::size_t visCalcDate = 0xEC;           // u16
		constexpr std::size_t preCombineDate = 0xEE;        // u16 (CommonLib comments say F0, but sizeof == 0xF0)

		constexpr std::uint16_t kInterior = 1u << 0;
	}

	// ---- LOADED_CELL_DATA (sizeof 0x218) --------------------------------
	namespace LOADED_CELL_DATA
	{
		constexpr std::size_t preCombined = 0x0C0;                // BSTArray<NiPointer<NiNode>>
		constexpr std::size_t combinedGeometry = 0x188;           // void* (unknown)
		constexpr std::size_t combinedGeometryTask = 0x190;       // QueuedFile*
		constexpr std::size_t portalGraph = 0x1B8;                // BSPortalGraph*
		constexpr std::size_t cell3D = 0x1C0;                     // NiNode*
		constexpr std::size_t combinedObjects = 0x1E0;            // NiNode*
		constexpr std::size_t combinedStaticCollision = 0x1E8;    // NiNode*
		constexpr std::size_t combinedObjectsAttached = 0x210;    // u32
		constexpr std::size_t refsFullyLoaded = 0x215;            // bool
		constexpr std::size_t combinedObjectsRegistered = 0x216;  // bool
	}

	// ---- BSTArray<T> (sizeof 0x18) --------------------------------------
	namespace BSTArray
	{
		constexpr std::size_t data = 0x00;      // T*
		constexpr std::size_t capacity = 0x08;  // u32
		constexpr std::size_t size = 0x10;      // u32
	}

	// ---- ExtraDataList / BaseExtraList / BSExtraData --------------------
	namespace ExtraDataList
	{
		constexpr std::size_t head = 0x08;   // BSExtraData* (BaseExtraList @ 08)
		constexpr std::size_t flags = 0x18;  // u8* presence bitfield
	}

	namespace BSExtraData
	{
		constexpr std::size_t next = 0x08;  // BSExtraData*
		constexpr std::size_t type = 0x12;  // u8
	}

	namespace ExtraType
	{
		constexpr std::uint8_t kCellPrevisRefs = 0x15;
		constexpr std::uint8_t kEnableStateParent = 0x36;
		constexpr std::uint8_t kWorkshop = 0xBF;
		constexpr std::uint8_t kCellCombinedRefs = 0xC5;
	}

	// ---- NiObjectNET / NiAVObject / NiNode ------------------------------
	namespace NiAVObject
	{
		constexpr std::size_t name = 0x10;    // BSFixedString (BSStringPool::Entry*)
		constexpr std::size_t parent = 0x28;  // NiNode*
		constexpr std::size_t flags = 0x108;  // u64; bit 0 = app-culled (hidden), as in Gamebryo
	}

	namespace NiNode
	{
		constexpr std::size_t children = 0x120;  // NiTObjectArray<NiPointer<NiAVObject>>
	}

	namespace NiTArray
	{
		constexpr std::size_t data = 0x08;      // T*
		constexpr std::size_t capacity = 0x10;  // u16
		constexpr std::size_t freeIdx = 0x12;   // u16
		constexpr std::size_t size = 0x14;      // u16
	}

	// ---- Workshop events -------------------------------------------------
	// All three are { NiPointer<TESObjectREFR> workshop; <payload> } (sizeof 0x10).
	struct ItemDestroyedEvent
	{
		const void* workshop;
		const void* objectDestroyed;
	};

	struct ItemPlacedEvent
	{
		const void* workshop;
		const void* placedItem;
	};

	struct WorkshopModeEvent
	{
		const void* workshop;
		bool        start;
	};

	enum class BSEventNotifyControl : std::int32_t
	{
		kContinue = 0,
		kStop = 1
	};

	// Matches the engine's BSTEventSink<T> vtable: [0] destructor, [1] ProcessEvent.
	template <class Event>
	class BSTEventSink
	{
	public:
		virtual ~BSTEventSink() = default;
		virtual BSEventNotifyControl ProcessEvent(const Event& a_event, void* a_source) = 0;
	};

	// ---- Convenience readers ---------------------------------------------
	std::uint32_t FormID(const void* a_form) noexcept;
	std::uint8_t  FormType(const void* a_form) noexcept;
	std::uint32_t FormFlags(const void* a_form) noexcept;

	// Writes a_size bytes. Used only by the opt-in experiment. Returns false on access violation.
	bool SafeWriteRaw(void* a_dst, const void* a_src, std::size_t a_size) noexcept;

	// MSVC RTTI class name of a polymorphic engine object (e.g. "BSMultiBoundNode"),
	// or "" if the object has no recognizable vtable inside Fallout4.exe.
	std::string RttiName(const void* a_object) noexcept;

	// Reads a BSFixedString (pointer to BSStringPool::Entry). Returns "" if empty or unreadable.
	std::string FixedString(const void* a_entry) noexcept;

	// Name of an NiAVObject, or "" if unnamed/unreadable.
	std::string NodeName(const void* a_node) noexcept;

	// True if the extra data list has an entry of the given type, and returns it.
	const void* FindExtra(const void* a_extraList, std::uint8_t a_type) noexcept;
}
