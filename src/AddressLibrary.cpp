#include "AddressLibrary.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <fstream>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

namespace addrlib
{
	std::string GameVersion::ToString(char a_sep) const
	{
		return std::format("{}{}{}{}{}{}{}", major, a_sep, minor, a_sep, build, a_sep, sub);
	}

	bool QueryGameVersion(GameVersion& a_out)
	{
		wchar_t exePath[MAX_PATH]{};
		if (!GetModuleFileNameW(nullptr, exePath, MAX_PATH)) {
			return false;
		}

		DWORD      handle = 0;
		const auto size = GetFileVersionInfoSizeW(exePath, &handle);
		if (size == 0) {
			return false;
		}

		std::vector<std::byte> buffer(size);
		if (!GetFileVersionInfoW(exePath, 0, size, buffer.data())) {
			return false;
		}

		VS_FIXEDFILEINFO* info = nullptr;
		UINT              infoLen = 0;
		if (!VerQueryValueW(buffer.data(), L"\\", reinterpret_cast<void**>(&info), &infoLen) || !info) {
			return false;
		}

		a_out.major = HIWORD(info->dwFileVersionMS);
		a_out.minor = LOWORD(info->dwFileVersionMS);
		a_out.build = HIWORD(info->dwFileVersionLS);
		a_out.sub = LOWORD(info->dwFileVersionLS);
		return true;
	}

	bool Database::Load(const GameVersion& a_version, std::string& a_error)
	{
		_base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
		_nextGen = a_version.IsNextGen();
		_anniversary = a_version.major == 1 && a_version.minor >= 11;
		_path = std::format("Data/F4SE/Plugins/version-{}.bin", a_version.ToString('-'));

		std::ifstream file(_path, std::ios::binary);
		if (!file) {
			a_error = std::format("could not open {} - install 'Address Library for F4SE Plugins' for your game version", _path);
			return false;
		}

		std::uint64_t count = 0;
		if (!file.read(reinterpret_cast<char*>(&count), sizeof(count)) || count == 0 || count > 10'000'000) {
			a_error = std::format("{} has an invalid header", _path);
			return false;
		}

		_entries.resize(static_cast<std::size_t>(count));
		if (!file.read(reinterpret_cast<char*>(_entries.data()), static_cast<std::streamsize>(count * sizeof(Entry)))) {
			a_error = std::format("{} is truncated", _path);
			_entries.clear();
			return false;
		}

		// The 1.10.980 bin shipped unsorted once; sorting is cheap and makes lookups reliable.
		if (!std::ranges::is_sorted(_entries, {}, &Entry::id)) {
			std::ranges::sort(_entries, {}, &Entry::id);
		}
		return true;
	}

	std::uintptr_t Database::Address(std::uint64_t a_id) const
	{
		if (a_id == 0 || _entries.empty()) {
			return 0;
		}
		const auto it = std::ranges::lower_bound(_entries, a_id, {}, &Entry::id);
		if (it == _entries.end() || it->id != a_id) {
			return 0;
		}
		return _base + static_cast<std::uintptr_t>(it->offset);
	}

	Database& Get()
	{
		static Database db;
		return db;
	}
}
