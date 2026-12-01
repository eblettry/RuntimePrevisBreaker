// Tiny reader for Address Library for F4SE Plugins (version-X-Y-Z-0.bin).
//
// File format (Old-Gen and Next-Gen/Anniversary bins alike):
//   u64 count
//   count x { u64 id; u64 offset; }   sorted by id
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace addrlib
{
	struct GameVersion
	{
		std::uint32_t major{ 0 };
		std::uint32_t minor{ 0 };
		std::uint32_t build{ 0 };
		std::uint32_t sub{ 0 };

		// Next-Gen (1.10.980+) and Anniversary (1.11.x) share one ID numbering.
		[[nodiscard]] bool IsNextGen() const noexcept
		{
			if (major != 1) {
				return major > 1;
			}
			if (minor != 10) {
				return minor > 10;
			}
			return build >= 980;
		}

		[[nodiscard]] std::string ToString(char a_sep = '.') const;
	};

	// Reads the version straight from Fallout4.exe's version resource.
	bool QueryGameVersion(GameVersion& a_out);

	class Database
	{
	public:
		bool Load(const GameVersion& a_version, std::string& a_error);

		// Returns the absolute address for an ID, or 0 if the ID is not in the file.
		[[nodiscard]] std::uintptr_t Address(std::uint64_t a_id) const;

		// Picks the Old-Gen or Next-Gen ID for the running game.
		[[nodiscard]] std::uintptr_t Address(std::uint64_t a_ogID, std::uint64_t a_ngID) const
		{
			return Address(_nextGen ? a_ngID : a_ogID);
		}

		// For globals whose ID changed again in Anniversary (1.11.x). On 1.10.984 and
		// 1.11.x, tries that version's ID first and falls back to the other one.
		[[nodiscard]] std::uintptr_t Address(std::uint64_t a_ogID, std::uint64_t a_ngID, std::uint64_t a_aeID) const
		{
			if (!_nextGen) {
				return Address(a_ogID);
			}
			const auto first = _anniversary ? a_aeID : a_ngID;
			const auto second = _anniversary ? a_ngID : a_aeID;
			const auto address = Address(first);
			return address ? address : Address(second);
		}

		[[nodiscard]] bool               IsNextGen() const noexcept { return _nextGen; }
		[[nodiscard]] std::uintptr_t     Base() const noexcept { return _base; }
		[[nodiscard]] const std::string& Path() const noexcept { return _path; }

	private:
		struct Entry
		{
			std::uint64_t id;
			std::uint64_t offset;
		};

		std::vector<Entry> _entries;
		std::uintptr_t     _base{ 0 };
		bool               _nextGen{ false };
		bool               _anniversary{ false };  // 1.11.x
		std::string        _path;
	};

	Database& Get();
}
