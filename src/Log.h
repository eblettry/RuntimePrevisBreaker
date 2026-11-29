#pragma once

#include <format>
#include <string>
#include <string_view>

namespace logger
{
	// Opens Documents\My Games\Fallout4\F4SE\RuntimePrevisBreaker.log (truncating it).
	bool Open();

	void Write(std::string_view a_line);

	template <class... Args>
	void Info(std::format_string<Args...> a_fmt, Args&&... a_args)
	{
		Write(std::format(a_fmt, std::forward<Args>(a_args)...));
	}
}
