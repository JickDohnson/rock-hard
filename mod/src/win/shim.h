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
void capture(bool on);                                   // Rock Hard takes the controls, or gives them back
std::string window_place();                              // GTA's picture on the desktop: x y width height, in pixels
FILE* open_file(const char* path, const char* mode);     // a path in UTF-8
}
namespace std { using win::open_file; }
#define fopen open_file
inline std::tm* localtime_r(const std::time_t* t, std::tm* to) { return localtime_s(to, t) ? nullptr : to; }
