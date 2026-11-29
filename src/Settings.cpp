#include "Settings.h"

#include <string>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

namespace settings
{
	namespace
	{
		constexpr auto kIni = L".\\Data\\F4SE\\Plugins\\RuntimePrevisBreaker.ini";

		int ReadInt(const wchar_t* a_section, const wchar_t* a_key, int a_default)
		{
			return static_cast<int>(GetPrivateProfileIntW(a_section, a_key, a_default, kIni));
		}

		void WriteInt(const wchar_t* a_section, const wchar_t* a_key, int a_value)
		{
			WritePrivateProfileStringW(a_section, a_key, std::to_wstring(a_value).c_str(), kIni);
		}
	}

	probe::Config Load()
	{
		probe::Config config;
		config.scrapMode = ReadInt(L"Fix", L"iScrapMode", 2);
		config.autoDetect = ReadInt(L"Fix", L"bAutoDetectBrokenCells", 1) != 0;
		config.settlementsOnly = ReadInt(L"Fix", L"bSettlementsOnly", 0) != 0;
		config.settlementRadius = ReadInt(L"Fix", L"iSettlementRadius", 2);
		config.includeInteriors = ReadInt(L"Fix", L"bIncludeInteriors", 1) != 0;
		config.respectGuardian = ReadInt(L"Fix", L"bRespectGuardian", 1) != 0;
		config.verbose = ReadInt(L"Log", L"bVerbose", 0) != 0;
		return config;
	}

	bool LoadResetFixedCells()
	{
		return ReadInt(L"Fix", L"bResetFixedCells", 0) != 0;
	}

	void Save(const probe::Config& a_config)
	{
		WriteInt(L"Fix", L"iScrapMode", a_config.scrapMode);
		WriteInt(L"Fix", L"bAutoDetectBrokenCells", a_config.autoDetect ? 1 : 0);
		WriteInt(L"Fix", L"bSettlementsOnly", a_config.settlementsOnly ? 1 : 0);
		WriteInt(L"Fix", L"iSettlementRadius", a_config.settlementRadius);
		WriteInt(L"Fix", L"bIncludeInteriors", a_config.includeInteriors ? 1 : 0);
		WriteInt(L"Fix", L"bRespectGuardian", a_config.respectGuardian ? 1 : 0);
		WriteInt(L"Log", L"bVerbose", a_config.verbose ? 1 : 0);
	}
}
