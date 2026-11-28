#include "Game.h"

#include <cstring>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

namespace game
{
	bool SafeReadRaw(const void* a_src, void* a_dst, std::size_t a_size) noexcept
	{
		if (!a_src || reinterpret_cast<std::uintptr_t>(a_src) < 0x10000) {
			return false;
		}
		__try {
			std::memcpy(a_dst, a_src, a_size);
			return true;
		} __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
			return false;
		}
	}

	std::uint32_t FormID(const void* a_form) noexcept
	{
		return ReadOr<std::uint32_t>(a_form, TESForm::formID, 0);
	}

	std::uint8_t FormType(const void* a_form) noexcept
	{
		return ReadOr<std::uint8_t>(a_form, TESForm::formType, 0xFF);
	}

	std::uint32_t FormFlags(const void* a_form) noexcept
	{
		return ReadOr<std::uint32_t>(a_form, TESForm::formFlags, 0);
	}

	std::string FixedString(const void* a_entry) noexcept
	{
		// BSStringPool::Entry { Entry* left; u16 flags; u16 crc; union { u32 length; Entry* right; }; char data[]; }
		constexpr std::uint16_t kShallow = 1u << 14;
		constexpr std::uint16_t kWide = 1u << 15;

		const void* entry = a_entry;
		for (int depth = 0; entry && depth < 8; ++depth) {
			std::uint16_t flags = 0;
			if (!SafeRead(entry, 0x08, flags)) {
				return {};
			}
			if (flags & kShallow) {
				entry = ReadPtr(entry, 0x10);
				continue;
			}
			if (flags & kWide) {
				return "<wide string>";
			}
			std::uint32_t length = 0;
			if (!SafeRead(entry, 0x10, length) || length == 0) {
				return {};
			}
			if (length > 256) {
				length = 256;
			}
			std::string result(length, '\0');
			if (!SafeReadRaw(static_cast<const std::byte*>(entry) + 0x18, result.data(), length)) {
				return {};
			}
			result.resize(std::strlen(result.c_str()));
			return result;
		}
		return {};
	}

	std::string NodeName(const void* a_node) noexcept
	{
		return FixedString(ReadPtr(a_node, NiAVObject::name));
	}

	const void* FindExtra(const void* a_extraList, std::uint8_t a_type) noexcept
	{
		if (!a_extraList) {
			return nullptr;
		}

		// Check the presence bitfield first, like BaseExtraList::HasType does.
		const void* flags = ReadPtr(a_extraList, ExtraDataList::flags);
		if (flags) {
			std::uint8_t byte = 0;
			if (SafeRead(flags, a_type / 8, byte) && (byte & (1u << (a_type % 8))) == 0) {
				return nullptr;
			}
		}

		const void* iter = ReadPtr(a_extraList, ExtraDataList::head);
		for (int guard = 0; iter && guard < 512; ++guard) {
			if (ReadOr<std::uint8_t>(iter, BSExtraData::type, 0) == a_type) {
				return iter;
			}
			iter = ReadPtr(iter, BSExtraData::next);
		}
		return nullptr;
	}
}
