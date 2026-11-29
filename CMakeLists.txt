cmake_minimum_required(VERSION 3.21)

project(RuntimePrevisBreaker VERSION 1.4.0 LANGUAGES CXX RC)

if(NOT WIN32)
	message(FATAL_ERROR "F4SE plugins are Windows DLLs. Build with MSVC or clang-cl targeting Windows x64.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static CRT, so players don't need a specific Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(RuntimePrevisBreaker SHARED
	src/main.cpp
	src/AddressLibrary.cpp
	src/Game.cpp
	src/Log.cpp
	src/Probe.cpp
	src/Settings.cpp
	src/UI.cpp
	${CMAKE_CURRENT_BINARY_DIR}/version.rc
)

# Windows file version info (shown in the DLL's Properties > Details).
configure_file(cmake/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)

target_compile_definitions(RuntimePrevisBreaker PRIVATE UNICODE _UNICODE)

# F4SE Menu Framework consumer header (optional in-game menu, resolved at runtime).
target_include_directories(RuntimePrevisBreaker PRIVATE third_party/F4SEMenuFramework)
set_source_files_properties(src/UI.cpp PROPERTIES COMPILE_DEFINITIONS
	"NOMINMAX;WIN32_LEAN_AND_MEAN;_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS")

if(MSVC)
	target_compile_options(RuntimePrevisBreaker PRIVATE /W4 /permissive- /utf-8 /EHsc /Zi)
	target_link_options(RuntimePrevisBreaker PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()

target_link_libraries(RuntimePrevisBreaker PRIVATE version shell32 ole32)
