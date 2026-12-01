// F4SE entry points. One DLL for Old-Gen (1.10.163), Next-Gen (1.10.984) and
// Anniversary (1.11.x):
//   * Old-Gen F4SE 0.6.x calls F4SEPlugin_Query, then F4SEPlugin_Load.
//   * Next-Gen/Anniversary F4SE 0.7.x reads the F4SEPlugin_Version export, then calls F4SEPlugin_Load.
// Addresses are resolved at runtime from the matching Address Library file.

#include "AddressLibrary.h"
#include "Log.h"
#include "Probe.h"
#include "Settings.h"
#include "UI.h"

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <string>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <Psapi.h>

#define F4SE_EXPORT extern "C" __declspec(dllexport)

namespace
{
	constexpr const char*   kPluginName = "RuntimePrevisBreaker";
	constexpr std::uint32_t kPluginVersion = 0x01040050;  // 1.4.5, packed like MAKE_EXE_VERSION(1, 4, 5)

	// ---- F4SE ABI (shared by 0.6.x and 0.7.x) -------------------------------
	struct F4SEInterface
	{
		std::uint32_t f4seVersion;
		std::uint32_t runtimeVersion;
		std::uint32_t editorVersion;
		std::uint32_t isEditor;
		void* (*QueryInterface)(std::uint32_t);
		std::uint32_t (*GetPluginHandle)();
		std::uint32_t (*GetReleaseIndex)();
	};

	struct PluginInfo
	{
		std::uint32_t infoVersion;
		const char*   name;
		std::uint32_t version;
	};

	struct F4SEMessage
	{
		const char*   sender;
		std::uint32_t type;
		std::uint32_t dataLen;
		void*         data;
	};

	using MessageCallback = void (*)(F4SEMessage*);

	struct F4SEMessagingInterface
	{
		std::uint32_t interfaceVersion;
		bool (*RegisterListener)(std::uint32_t, const char*, MessageCallback);
	};

	constexpr std::uint32_t kInterface_Messaging = 1;
	constexpr std::uint32_t kInterface_Serialization = 4;
	constexpr std::uint32_t kInterface_Task = 5;
	constexpr std::uint32_t kMessage_PostLoad = 0;
	constexpr std::uint32_t kMessage_PostPostLoad = 1;
	constexpr std::uint32_t kMessage_GameDataReady = 10;

	// ---- F4SE task interface: run code on the main thread every frame ----------
	class ITaskDelegate
	{
	public:
		virtual ~ITaskDelegate() = default;
		virtual void Run() = 0;
	};

	struct F4SETaskInterface
	{
		std::uint32_t interfaceVersion;
		void (*AddTask)(ITaskDelegate*);
		void (*AddUITask)(ITaskDelegate*);
		void (*AddTaskPermanent)(ITaskDelegate*);  // F4SE 0.7.0+ ONLY (0.6.x also reports version 2 but lacks it)
	};

	constexpr std::uint32_t kF4SE_0_7_0 = 0x00070000;  // MAKE_EXE_VERSION(0, 7, 0)

	bool g_installed = false;
	bool g_resetFixedCells = false;  // read from the INI at startup, before any save loads

	class FrameTask final : public ITaskDelegate
	{
	public:
		void Run() override
		{
			if (g_installed) {
				probe::OnFrame();
			}
		}
	};

	FrameTask g_frameTask;

	// Fallback for F4SE 0.6.x (Old-Gen): a one-shot task, queued from a helper
	// thread every 200 ms. The work itself still runs on the game's main thread.
	class OneShotTask final : public ITaskDelegate
	{
	public:
		void Run() override
		{
			if (g_installed) {
				probe::OnFrame();
			}
		}
	};

	void StartTaskPump(F4SETaskInterface* a_task)
	{
		std::thread([a_task] {
			for (;;) {
				std::this_thread::sleep_for(std::chrono::milliseconds(200));
				if (g_installed) {
					a_task->AddTask(new OneShotTask());  // F4SE runs it on the main thread, then deletes it
				}
			}
		}).detach();
	}

	// ---- F4SE serialization (co-save) ------------------------------------------
	struct F4SESerializationInterface;
	using SerializationCallback = void (*)(const F4SESerializationInterface*);

	struct F4SESerializationInterface
	{
		std::uint32_t version;
		void (*SetUniqueID)(std::uint32_t, std::uint32_t);
		void (*SetRevertCallback)(std::uint32_t, SerializationCallback);
		void (*SetSaveCallback)(std::uint32_t, SerializationCallback);
		void (*SetLoadCallback)(std::uint32_t, SerializationCallback);
		void (*SetFormDeleteCallback)(std::uint32_t, void*);
		bool (*WriteRecord)(std::uint32_t, std::uint32_t, const void*, std::uint32_t);
		bool (*OpenRecord)(std::uint32_t, std::uint32_t);
		bool (*WriteRecordData)(const void*, std::uint32_t);
		bool (*GetNextRecordInfo)(std::uint32_t*, std::uint32_t*, std::uint32_t*);
		std::uint32_t (*ReadRecordData)(void*, std::uint32_t);
		bool (*ResolveHandle)(std::uint64_t, std::uint64_t*);
		bool (*ResolveFormID)(std::uint32_t, std::uint32_t*);
	};

	constexpr std::uint32_t kUniqueID = 'PVPB';
	constexpr std::uint32_t kRecordCells = 'CELS';
	constexpr std::uint32_t kRecordExcluded = 'EXCL';  // 1.4.5+: u32 count, count x u32 formID; older builds skip it
	// Record versions: 1 = u32 count, count x u32 formID (1.0-1.1)
	//                  2 = u32 count, count x { u32 formID, u32 flags } (1.2+; flag bit 0 = sticky)
	constexpr std::uint32_t kRecordVersion = 2;
	constexpr std::uint32_t kFlagSticky = 1u << 0;
	constexpr std::uint32_t kFlagManual = 1u << 1;  // 1.4.5+; manual cells also set kFlagSticky

	void OnSave(const F4SESerializationInterface* a_intfc)
	{
		const auto cells = probe::GetMarkedCells();
		if (a_intfc->OpenRecord(kRecordCells, kRecordVersion)) {
			const auto count = static_cast<std::uint32_t>(cells.size());
			a_intfc->WriteRecordData(&count, sizeof(count));
			for (const auto& cell : cells) {
				const std::uint32_t entry[2] = { cell.formID, (cell.sticky ? kFlagSticky : 0u) | (cell.manual ? kFlagManual : 0u) };
				a_intfc->WriteRecordData(entry, sizeof(entry));
			}
		}
		const auto excluded = probe::GetExcludedCellIDs();
		if (a_intfc->OpenRecord(kRecordExcluded, 1)) {
			const auto count = static_cast<std::uint32_t>(excluded.size());
			a_intfc->WriteRecordData(&count, sizeof(count));
			if (count) {
				a_intfc->WriteRecordData(excluded.data(), count * sizeof(std::uint32_t));
			}
		}
		logger::Info("co-save: saved {} cell(s) with previs off, {} excluded", cells.size(), excluded.size());
	}

	void OnLoad(const F4SESerializationInterface* a_intfc)
	{
		probe::Revert();
		std::uint32_t type = 0, version = 0, length = 0;
		while (a_intfc->GetNextRecordInfo(&type, &version, &length)) {
			if (type == kRecordExcluded && version == 1) {
				std::uint32_t count = 0;
				a_intfc->ReadRecordData(&count, sizeof(count));
				std::vector<std::uint32_t> ids;
				for (std::uint32_t i = 0; i < count && i < 100'000; ++i) {
					std::uint32_t oldID = 0, newID = 0;
					if (a_intfc->ReadRecordData(&oldID, sizeof(oldID)) != sizeof(oldID)) {
						break;
					}
					if (a_intfc->ResolveFormID(oldID, &newID)) {
						ids.push_back(newID);
					}
				}
				probe::AddExcludedCellIDs(ids);
				if (!ids.empty()) {
					logger::Info("co-save: loaded {} cell(s) excluded from auto-detection", ids.size());
				}
				continue;
			}
			if (type != kRecordCells || (version != 1 && version != 2)) {
				continue;
			}
			std::uint32_t count = 0;
			a_intfc->ReadRecordData(&count, sizeof(count));
			std::vector<probe::MarkedCell> cells;
			for (std::uint32_t i = 0; i < count && i < 100'000; ++i) {
				std::uint32_t oldID = 0, flags = 0, newID = 0;
				if (a_intfc->ReadRecordData(&oldID, sizeof(oldID)) != sizeof(oldID)) {
					break;
				}
				if (version >= 2 && a_intfc->ReadRecordData(&flags, sizeof(flags)) != sizeof(flags)) {
					break;
				}
				if (a_intfc->ResolveFormID(oldID, &newID)) {  // handles load-order changes
					cells.push_back({ newID, (flags & kFlagSticky) != 0, (flags & kFlagManual) != 0 });
				}
			}
			if (g_resetFixedCells) {
				logger::Info("co-save: bResetFixedCells=1, discarded {} saved cell(s); previs is back on there until re-detected", cells.size());
				continue;
			}
			probe::AddMarkedCells(cells);
			logger::Info("co-save: loaded {} cell(s) with previs off", cells.size());
		}
	}

	void OnRevert(const F4SESerializationInterface*)
	{
		probe::Revert();
	}

	// Precombine and Previs Guardian (Nexus mod 107272) is an F4SE plugin; look for
	// its DLL among the loaded modules once all plugins have loaded.
	void DetectGuardian()
	{
		static bool done = false;
		if (done) {
			return;
		}
		done = true;

		HMODULE    modules[1024]{};
		DWORD      needed = 0;
		const auto process = GetCurrentProcess();
		if (!K32EnumProcessModules(process, modules, sizeof(modules), &needed)) {
			return;
		}
		const auto count = std::min<DWORD>(needed / sizeof(HMODULE), 1024);
		for (DWORD i = 0; i < count; ++i) {
			wchar_t name[MAX_PATH]{};
			if (!K32GetModuleBaseNameW(process, modules[i], name, MAX_PATH)) {
				continue;
			}
			std::wstring lower(name);
			for (auto& c : lower) {
				c = static_cast<wchar_t>(towlower(c));
			}
			if (lower.find(L"previsguardian") != std::wstring::npos) {
				probe::SetGuardianDetected(true);
				std::string narrow;
				for (const auto c : lower) {
					narrow += c < 128 ? static_cast<char>(c) : '?';
				}
				logger::Info("detected Precombine and Previs Guardian ({})", narrow);
				return;
			}
		}
	}

	void OnF4SEMessage(F4SEMessage* a_msg)
	{
		if (!a_msg) {
			return;
		}
		// After every plugin's F4SEPlugin_Load: F4SE Menu Framework is loaded by now, if installed.
		if (a_msg->type == kMessage_PostLoad || a_msg->type == kMessage_PostPostLoad) {
			DetectGuardian();
			ui::Register();
			return;
		}
		if (a_msg->type != kMessage_GameDataReady) {
			return;
		}
		// GameDataReady is sent with data = true when loading finishes (and false when data unloads).
		if (!a_msg->data) {
			return;
		}
		static bool installed = false;
		if (installed) {
			return;
		}
		installed = true;
		const auto config = settings::Load();  // Data/F4SE/Plugins/RuntimePrevisBreaker.ini
		g_resetFixedCells = settings::LoadResetFixedCells();
		logger::Info("game data ready, installing event sinks");
		const bool ok = probe::Install(config);
		g_installed = true;
		if (ok) {
			logger::Info("ready. Enter workshop mode and scrap something.");
		} else {
			logger::Info("some sinks failed to install; the log above says which.");
		}
	}
}

// ---- Next-Gen / Anniversary F4SE version data ------------------------------
struct F4SEPluginVersionData
{
	std::uint32_t dataVersion;
	std::uint32_t pluginVersion;
	char          name[256];
	char          author[256];
	std::uint32_t addressIndependence;
	std::uint32_t structureIndependence;
	std::uint32_t compatibleVersions[16];
	std::uint32_t seVersionRequired;
	std::uint32_t reservedNonBreaking;
	std::uint32_t reservedBreaking;
	std::uint8_t  reserved[512];
};
static_assert(offsetof(F4SEPluginVersionData, addressIndependence) == 0x208);
static_assert(offsetof(F4SEPluginVersionData, compatibleVersions) == 0x210);
static_assert(sizeof(F4SEPluginVersionData) == 0x45C);

F4SE_EXPORT F4SEPluginVersionData F4SEPlugin_Version = {
	1,               // dataVersion
	kPluginVersion,  // pluginVersion
	"RuntimePrevisBreaker",
	"RuntimePrevisBreaker contributors",
	// F4SE 0.7.x for 1.10.984 checks bit 1; F4SE for 1.11.137+ checks bit 2.
	// Setting both lets the same DLL load on Next-Gen and Anniversary.
	(1u << 1) | (1u << 2),  // addressIndependence: Address Library 1.10.980+ and 1.11.137+
	(1u << 1) | (1u << 2),  // structureIndependence: 1.10.980+ and 1.11.137+ layouts
	{ 0 },           // compatibleVersions: none listed -> any version (address library)
	0,               // seVersionRequired
	0,
	0,
	{ 0 }
};

// ---- Old-Gen F4SE ------------------------------------------------------------
F4SE_EXPORT bool F4SEPlugin_Query(const F4SEInterface* a_f4se, PluginInfo* a_info)
{
	a_info->infoVersion = 1;
	a_info->name = kPluginName;
	a_info->version = kPluginVersion;
	return a_f4se && !a_f4se->isEditor;
}

// ---- Both ------------------------------------------------------------------
F4SE_EXPORT bool F4SEPlugin_Load(const F4SEInterface* a_f4se)
{
	if (!a_f4se || a_f4se->isEditor) {
		return false;
	}

	logger::Open();
	logger::Info("Runtime Previs Breaker 1.4.5");

	addrlib::GameVersion version;
	if (!addrlib::QueryGameVersion(version)) {
		logger::Info("ERROR: could not read Fallout4.exe version");
		return false;
	}
	logger::Info("game version {} ({})", version.ToString(), version.IsNextGen() ? "Next-Gen/Anniversary IDs" : "Old-Gen IDs");

	std::string error;
	if (!addrlib::Get().Load(version, error)) {
		logger::Info("ERROR: {}", error);
		return false;
	}
	logger::Info("address library: {}", addrlib::Get().Path());

	auto* messaging = static_cast<F4SEMessagingInterface*>(a_f4se->QueryInterface(kInterface_Messaging));
	if (!messaging || !messaging->RegisterListener(a_f4se->GetPluginHandle(), "F4SE", OnF4SEMessage)) {
		logger::Info("ERROR: could not register for F4SE messages");
		return false;
	}

	auto* task = static_cast<F4SETaskInterface*>(a_f4se->QueryInterface(kInterface_Task));
	if (task && a_f4se->f4seVersion >= kF4SE_0_7_0 && task->AddTaskPermanent) {
		task->AddTaskPermanent(&g_frameTask);
		logger::Info("per-frame task registered (keeps previs off after cell reloads)");
	} else if (task && task->AddTask) {
		StartTaskPump(task);
		logger::Info("older F4SE: using a 200 ms main-thread task instead of a per-frame task");
	} else {
		logger::Info("note: no F4SE task interface; previs fix will not be re-applied after cell reloads");
	}

	auto* serial = static_cast<F4SESerializationInterface*>(a_f4se->QueryInterface(kInterface_Serialization));
	if (serial) {
		const auto handle = a_f4se->GetPluginHandle();
		serial->SetUniqueID(handle, kUniqueID);
		serial->SetSaveCallback(handle, OnSave);
		serial->SetLoadCallback(handle, OnLoad);
		serial->SetRevertCallback(handle, OnRevert);
	} else {
		logger::Info("note: no serialization interface; fixed cells will not be remembered across saves");
	}

	return true;
}
