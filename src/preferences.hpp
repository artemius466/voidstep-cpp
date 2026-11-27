#pragma once

#include "course.hpp"

#include <array>
#include <filesystem>

namespace voidstep {

struct Preferences {
    static constexpr int DefaultFov = 75;
    static constexpr int MinFov = 60;
    static constexpr int MaxFov = 120;

    Preferences();
    void save() const;

    int fov = DefaultFov;
    bool lowRes = false;
    bool sound = true;
    MapOptions map;
    std::array<int, 8> best{};

private:
    std::filesystem::path path_;
};

} // namespace voidstep
