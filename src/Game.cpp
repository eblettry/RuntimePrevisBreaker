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

	bool SafeWriteRaw(void* a_dst, const void* a_src, std::size_t a_size) noexcept
	{
		if (!a_dst || reinterpret_cast<std::uintptr_t>(a_dst) < 0x10000) {
			return false;
		}
		__try {
			std::memcpy(a_dst, a_src, a_size);
			return true;
		} __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
			return false;
		}
	}

	namespace
	{
		struct ExeRange
		{
			std::uintptr_t base{ 0 };
			std::uintptr_t end{ 0 };
		};

		ExeRange GetExeRange() noexcept
		{
			static const ExeRange range = [] {
				ExeRange r;
				const auto  base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
				const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
				const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
				r.base = base;
				r.end = base + nt->OptionalHeader.SizeOfImage;
				return r;
			}();
			return range;
		}
	}

	std::string RttiName(const void* a_object) noexcept
	{
		// object -> vtable -> CompleteObjectLocator (at vtable[-1]) -> TypeDescriptor -> ".?AVName@@"
		const auto exe = GetExeRange();
		const auto inExe = [&](std::uintptr_t a) { return a >= exe.base && a < exe.end; };

		const auto vtable = reinterpret_cast<std::uintptr_t>(ReadPtr(a_object, 0));
		if (!inExe(vtable)) {
			return {};
		}
		const auto col = reinterpret_cast<std::uintptr_t>(ReadPtr(reinterpret_cast<const void*>(vtable - 8), 0));
		if (!inExe(col) || ReadOr<std::uint32_t>(reinterpret_cast<const void*>(col), 0, 0) != 1) {
			return {};
		}
		const auto tdRva = ReadOr<std::uint32_t>(reinterpret_cast<const void*>(col), 0x0C, 0);
		const auto td = exe.base + tdRva;
		if (!tdRva || !inExe(td)) {
			return {};
		}
		char name[128]{};
		if (!SafeReadRaw(reinterpret_cast<const void*>(td + 0x10), name, sizeof(name) - 1)) {
			return {};
		}
		std::string mangled(name);
		// ".?AVBSMultiBoundNode@@" -> "BSMultiBoundNode"; nested "Name@Outer@@" -> "Outer::Name"
		if (mangled.rfind(".?A", 0) != 0 || mangled.size() < 6) {
			return mangled;
		}
		mangled = mangled.substr(4);
		if (const auto at = mangled.find("@@"); at != std::string::npos) {
			mangled.resize(at);
		}
		std::string result;
		std::size_t pos = mangled.size();
		while (true) {
			const auto at = mangled.rfind('@', pos == 0 ? 0 : pos - 1);
			if (at == std::string::npos || pos == 0) {
				result += mangled.substr(0, pos);
				break;
			}
			result += mangled.substr(at + 1, pos - at - 1) + "::";
			pos = at;
		}
		return result;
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
