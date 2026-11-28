#include "preferences.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>

namespace voidstep {
namespace {

namespace fs = std::filesystem;

fs::path environmentPath(const char* name) {
    const auto* value = std::getenv(name);
    return value ? fs::path(value) : fs::path{};
}

fs::path savePath() {
    auto directory = environmentPath("XDG_CONFIG_HOME");
    if (directory.empty()) {
#if defined(_WIN32)
        directory = environmentPath("APPDATA");
#elif defined(__APPLE__)
        directory = environmentPath("HOME");
        if (!directory.empty()) directory /= "Library/Application Support";
#else
        directory = environmentPath("HOME");
        if (!directory.empty()) directory /= ".config";
#endif
    }
    if (directory.empty()) directory = ".";
    return directory / "voidstep-cpp" / "preferences.txt";
}

} // namespace

Preferences::Preferences() : path_(savePath()) {
    std::ifstream file(path_);
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream entry(line);
        std::string key;
        int value = 0;
        if (!(entry >> key >> value)) continue;
        if (key == "fov") fov = std::clamp(value, MinFov, MaxFov);
        else if (key == "lowRes") lowRes = value != 0;
        else if (key == "sound") sound = value != 0;
        else if (key == "obstacles") map.obstacles = value != 0;
        else if (key == "bends") map.bends = value != 0;
        else if (key == "gaps") map.gaps = value != 0;
        else if (key == "tourBest") tourBest = std::max(0, value);
        else if (key == "theme" && value >= 0 && value < static_cast<int>(ThemeNames.size())) {
            theme = static_cast<Theme>(value);
        }
        else if (key == "best" && value >= 0 && value < static_cast<int>(best.size())) {
            int record = 0;
            if (entry >> record) best[value] = std::max(0, record);
        }
    }
}

void Preferences::save() const {
    std::error_code ec;
    fs::create_directories(path_.parent_path(), ec);
    if (ec) return;

    auto temporary = path_;
    temporary += ".tmp";
    std::ofstream file(temporary, std::ios::trunc);
    file << "fov " << fov << '\n'
         << "lowRes " << lowRes << '\n'
         << "sound " << sound << '\n'
         << "obstacles " << map.obstacles << '\n'
         << "bends " << map.bends << '\n'
         << "gaps " << map.gaps << '\n'
         << "theme " << static_cast<int>(theme) << '\n'
         << "tourBest " << tourBest << '\n';
    for (std::size_t i = 0; i < best.size(); ++i) file << "best " << i << ' ' << best[i] << '\n';
    file.close();
    if (file) fs::rename(temporary, path_, ec);
}

} // namespace voidstep
