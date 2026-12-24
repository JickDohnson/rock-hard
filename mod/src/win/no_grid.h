// In the place of ../grid.h on Windows, where only VISE puts the icon on the phone. SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../pengvin_abi.h"
#include <functional>
#include <string>

class Grid {
public:
    std::string trouble;
    void start(const Host*, std::function<void(const std::string&)>, std::function<bool()>) {}
    void stop() {}
    void again() {}
    bool tick(bool) { return false; }
    bool picked() const { return false; }
    void pick() {}
};
