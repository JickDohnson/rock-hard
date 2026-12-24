// What rock_hard.cpp uses that Windows has under another name. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near
#undef far
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <sys/types.h>

namespace win {                                          // host.cpp has these
uint64_t now_ns();                                       // the clock Electron's process.hrtime reads
std::string settings_list();                             // all settings, as JSON
void wish(const std::string& key, int64_t value);        // the player set one
void capture(bool on);                                   // Rock Hard takes the controls, or gives them back
std::string window_place();                              // GTA's picture on the desktop: x y width height, in pixels
void frame_taken(uint64_t& ns, uint64_t& number);         // the last of GTA's frames taken: when it was done, and which it was
bool there(const std::string& path);                     // a file, by its path in UTF-8
void drop(const std::string& path);
FILE* open_file(const char* path, const char* mode);     // a path in UTF-8
}
namespace std { using win::open_file; }
#define fopen open_file
inline std::tm* localtime_r(const std::time_t* t, std::tm* to) { return localtime_s(to, t) ? nullptr : to; }
