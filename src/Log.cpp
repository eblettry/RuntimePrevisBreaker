#include "Log.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <KnownFolders.h>
#include <ShlObj.h>

namespace logger
{
	namespace
	{
		std::mutex    g_lock;
		std::ofstream g_file;

		std::filesystem::path LogPath()
		{
			PWSTR      raw = nullptr;
			const auto hr = SHGetKnownFolderPath(FOLDERID_Documents, KF_FLAG_DEFAULT, nullptr, &raw);
			std::filesystem::path docs;
			if (SUCCEEDED(hr) && raw) {
				docs = raw;
			}
			CoTaskMemFree(raw);
			if (docs.empty()) {
				return "RuntimePrevisBreaker.log";
			}
			return docs / "My Games" / "Fallout4" / "F4SE" / "RuntimePrevisBreaker.log";
		}
	}

	bool Open()
	{
		const std::scoped_lock lock{ g_lock };
		const auto             path = LogPath();
		std::error_code        ec;
		std::filesystem::create_directories(path.parent_path(), ec);
		g_file.open(path, std::ios::out | std::ios::trunc);
		return g_file.is_open();
	}

	void Write(std::string_view a_line)
	{
		const std::scoped_lock lock{ g_lock };
		if (!g_file.is_open()) {
			return;
		}
		SYSTEMTIME t{};
		GetLocalTime(&t);
		g_file << std::format("[{:02}:{:02}:{:02}.{:03}] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds)
			   << a_line << '\n';
		g_file.flush();
	}
}
