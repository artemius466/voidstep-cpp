#include "course.hpp"
#include "preferences.hpp"
#include "renderer.hpp"

#include <raylib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace voidstep {
namespace {

constexpr Color Ink{16, 18, 15, 255};
constexpr Color Panel{23, 27, 20, 255};
constexpr Color Line{58, 66, 50, 255};
constexpr Color Muted{182, 189, 166, 255};
constexpr Color Paper{239, 241, 228, 255};
constexpr Color Acid{219, 239, 105, 255};
constexpr Color Shadow{8, 12, 7, 255};
constexpr std::array TourThemes{Theme::Acid, Theme::Panelka, Theme::Aztec, Theme::Neon};

enum class Screen { Main, Play, Singleplayer, FreeRoam, Running, Paused, Finished };
enum class Action { None, Play, Singleplayer, FreeRoam, Main, Back, Start, StartTour, Resume, Restart, Settings, Done, Quit };
enum class GameMode { FreeRoam, WorldTour };

const char* themeName(Theme theme) { return ThemeNames[static_cast<int>(theme)]; }

float smoothRamp(double start, double end, double value) {
    const auto t = std::clamp((value - start) / (end - start), 0.0, 1.0);
    return static_cast<float>(t * t * (3 - 2 * t));
}

Font loadFont(const char* name, int size) {
    const auto path = (std::filesystem::path(GetApplicationDirectory()) / "assets" / name).string();
    if (!FileExists(path.c_str())) return GetFontDefault();
    const auto font = LoadFontEx(path.c_str(), size, nullptr, 0);
    if (font.texture.id != GetFontDefault().texture.id) SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
    return font;
}

class MenuUi {
public:
    MenuUi() : mono_(loadFont("IBMPlexMono-Medium.ttf", 40)), title_(loadFont("Barlow-BlackItalic.ttf", 128)) {}

    ~MenuUi() {
        if (mono_.texture.id != GetFontDefault().texture.id) UnloadFont(mono_);
        if (title_.texture.id != GetFontDefault().texture.id) UnloadFont(title_);
    }

    void focus(int index) {
        focus_ = index;
        dragging_ = false;
        dropdownOpen_ = false;
    }

    bool dismissDropdown() {
        if (!dropdownOpen_) return false;
        dropdownOpen_ = false;
        return true;
    }

    void begin(int count) {
        count_ = count;
        item_ = 0;
        mouse_ = GetMousePosition();
        click_ = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        clickable_ = false;
        enter_ = IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE);
        if (IsKeyPressed(KEY_TAB)) {
            dismissDropdown();
            const bool reverse = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            moveFocus(reverse ? -1 : 1);
        } else if (!dropdownOpen_ && IsKeyPressed(KEY_UP)) {
            moveFocus(-1);
        } else if (!dropdownOpen_ && IsKeyPressed(KEY_DOWN)) {
            moveFocus(1);
        }
    }

    void end() const { SetMouseCursor(clickable_ ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT); }

    void label(const char* value, float x, float y, float size, Color color = Paper) const {
        DrawTextEx(mono_, value, {x, y}, size, 0, color);
    }

    float width(const char* value, float size) const { return MeasureTextEx(mono_, value, size, 0).x; }

    void heading(const char* value, float x, float y, float size, const char* accent = nullptr) const {
        DrawTextEx(title_, value, {x + 3, y + 4}, size, 0, Shadow);
        DrawTextEx(title_, value, {x, y}, size, 0, Paper);
        if (accent) {
            const auto secondX = x + MeasureTextEx(title_, value, size, 0).x;
            DrawTextEx(title_, accent, {secondX + 3, y + 4}, size, 0, Shadow);
            DrawTextEx(title_, accent, {secondX, y}, size, 0, Acid);
        }
    }

    bool button(Rectangle box, const char* text, bool primary = false, bool disabled = false) {
        const auto interaction = disabled ? Item{} : interact(box);
        const Color background = disabled ? Color{22, 27, 19, 240}
            : primary ? (interaction.hovered ? Color{231, 248, 130, 255} : Acid)
            : interaction.hovered ? Color{42, 53, 34, 255} : Color{32, 39, 28, 249};
        const Color edge = primary || interaction.focused ? Acid : Color{86, 96, 74, 255};
        const Color foreground = disabled ? Color{135, 144, 118, 255} : primary ? Ink : Paper;
        DrawRectangleRec(box, background);
        DrawRectangleLinesEx(box, 1, edge);
        DrawRectangleRec({box.x, box.y, 3, box.height}, edge);
        label(text, box.x + 18, box.y + (box.height - 16) / 2, 16, foreground);

        const auto right = box.x + box.width - 19;
        const auto center = box.y + box.height / 2;
        if (disabled) {
            label("Soon", right - width("Soon", 12), center - 6, 12, foreground);
        } else {
            DrawLineEx({right - 12, center}, {right, center}, 1.5f, foreground);
            DrawLineEx({right - 5, center - 5}, {right, center}, 1.5f, foreground);
            DrawLineEx({right - 5, center + 5}, {right, center}, 1.5f, foreground);
        }
        return interaction.pressed;
    }

    bool textButton(Rectangle box, const char* text) {
        const auto interaction = interact(box);
        const auto color = interaction.hovered || interaction.focused ? Acid : Muted;
        label(text, box.x, box.y + (box.height - 14) / 2, 14, color);
        return interaction.pressed;
    }

    bool toggle(Rectangle box, const char* text, bool& value) {
        const auto interaction = interact(box);
        if (interaction.pressed) value = !value;
        DrawRectangleRec(box, interaction.hovered ? Color{35, 44, 29, 255} : Color{20, 27, 19, 247});
        DrawLineEx({box.x, box.y}, {box.x + box.width, box.y}, 1, interaction.focused ? Acid : Line);
        label(text, box.x + 12, box.y + (box.height - 15) / 2, 15);
        const Rectangle toggle{box.x + box.width - 48, box.y + (box.height - 19) / 2, 36, 19};
        DrawRectangleRec(toggle, value ? Color{41, 52, 26, 255} : Color{34, 41, 30, 255});
        DrawRectangleLinesEx(toggle, 1, value ? Acid : Muted);
        DrawRectangleRec({toggle.x + (value ? 20 : 4), toggle.y + 4, 12, 11}, value ? Acid : Muted);
        return interaction.pressed;
    }

    void themeDropdown(Rectangle box, Theme value) {
        const auto interaction = interact(box, true);
        if (interaction.clicked || (!dropdownOpen_ && interaction.pressed)) {
            dropdownOpen_ = !dropdownOpen_;
            dropdownSelection_ = static_cast<int>(value);
            enter_ = false;
        }
        DrawRectangleRec(box, interaction.hovered ? Color{42, 53, 34, 255} : Color{32, 39, 28, 249});
        DrawRectangleLinesEx(box, 1, interaction.focused ? Acid : Line);
        const float right = box.x + box.width - 18, center = box.y + box.height / 2;
        label("Level theme", box.x + 12, center - 7.5f, 15);
        const auto* name = themeName(value);
        label(name, right - 16 - width(name, 15), center - 7.5f, 15, Acid);
        const float direction = dropdownOpen_ ? -1 : 1;
        DrawLineEx({right - 5, center - 2 * direction}, {right, center + 3 * direction}, 1.5f, Acid);
        DrawLineEx({right + 5, center - 2 * direction}, {right, center + 3 * direction}, 1.5f, Acid);
    }

    bool themeChoices(Rectangle box, Theme& value) {
        if (!dropdownOpen_) return false;
        constexpr int count = static_cast<int>(ThemeNames.size());
        constexpr float rowHeight = 32;
        const Rectangle popup{box.x, box.y + box.height + 2, box.width, rowHeight * count};
        if (click_ && !CheckCollisionPointRec(mouse_, popup) && !CheckCollisionPointRec(mouse_, box)) {
            dismissDropdown();
            return false;
        }
        dropdownSelection_ += IsKeyPressed(KEY_DOWN) || IsKeyPressedRepeat(KEY_DOWN);
        dropdownSelection_ -= IsKeyPressed(KEY_UP) || IsKeyPressedRepeat(KEY_UP);
        dropdownSelection_ = (dropdownSelection_ + count) % count;
        DrawRectangleRec({popup.x + 3, popup.y + 3, popup.width, popup.height}, Shadow);
        DrawRectangleRec(popup, Panel);
        int choice = enter_ ? dropdownSelection_ : -1;
        for (int i = 0; i < count; ++i) {
            const Rectangle row{popup.x + 1, popup.y + i * rowHeight, popup.width - 2, rowHeight};
            const bool hovered = CheckCollisionPointRec(mouse_, row);
            if (hovered) {
                clickable_ = true;
                if (click_) choice = i;
            }
            if (hovered || i == dropdownSelection_) DrawRectangleRec(row, Color{42, 53, 34, 255});
            if (i == dropdownSelection_) DrawRectangleRec({row.x, row.y, 2, row.height}, Acid);
            const bool selected = i == static_cast<int>(value);
            label(ThemeNames[i], row.x + 12, row.y + 8, 15, selected ? Acid : Paper);
            if (selected) DrawRectangleRec({row.x + row.width - 21, row.y + 13, 6, 6}, Acid);
        }
        DrawRectangleLinesEx(popup, 1, Acid);
        if (choice < 0) return false;
        dismissDropdown();
        const auto next = static_cast<Theme>(choice);
        const bool changed = value != next;
        value = next;
        return changed;
    }

    bool slider(Rectangle box, int& value, int min, int max) {
        const int previous = value;
        const auto interaction = interact(box);
        const float lineStart = box.x + 7, lineEnd = box.x + box.width - 7;
        if (interaction.clicked) dragging_ = true;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) dragging_ = false;
        if (dragging_) {
            const float portion = std::clamp((mouse_.x - lineStart) / (lineEnd - lineStart), 0.0f, 1.0f);
            value = min + static_cast<int>(std::round(portion * (max - min)));
        } else if (interaction.focused) {
            value += IsKeyPressed(KEY_RIGHT) || IsKeyPressedRepeat(KEY_RIGHT);
            value -= IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT);
            value = std::clamp(value, min, max);
        }
        const float x = lineStart + (lineEnd - lineStart) * (value - min) / (max - min);
        const float y = box.y + box.height / 2;
        if (interaction.focused) DrawRectangleLinesEx(box, 1, Line);
        DrawLineEx({lineStart, y}, {lineEnd, y}, 2, Line);
        DrawLineEx({lineStart, y}, {x, y}, 2, Acid);
        DrawRectangleRec({x - 4, y - 7, 8, 14}, Acid);
        return value != previous;
    }

private:
    struct Item {
        bool hovered = false;
        bool focused = false;
        bool clicked = false;
        bool pressed = false;
    };

    void moveFocus(int direction) { focus_ = (focus_ + direction + count_) % count_; }

    Item interact(Rectangle box, bool dropdown = false) {
        const int index = item_++;
        const bool active = !dropdownOpen_ || dropdown;
        const bool hovered = active && CheckCollisionPointRec(mouse_, box);
        const bool clicked = hovered && click_;
        if (hovered) clickable_ = true;
        if (clicked) focus_ = index;
        const bool focused = focus_ == index;
        return {hovered, focused, clicked, clicked || (active && focused && enter_)};
    }

    Font mono_, title_;
    Vector2 mouse_{};
    int focus_ = 0, item_ = 0, count_ = 0;
    bool click_ = false, enter_ = false, clickable_ = false, dragging_ = false;
    bool dropdownOpen_ = false;
    int dropdownSelection_ = 0;
};

class SoundBank {
public:
    SoundBank() {
        InitAudioDevice();
        if (!IsAudioDeviceReady()) return;
        start_ = tone(143, 285, 0.11, 0.035);
        launch_ = tone(76, 370, 0.64, 0.032, true);
        land_ = tone(82, 38, 0.09, 0.043);
        end_ = tone(143, 31, 0.34, 0.048);
        for (std::size_t i = 0; i < jumps_.size(); ++i) {
            jumps_[i] = tone(112, 176 + (i + 1) * 9, 0.115, 0.024, true);
        }
    }

    ~SoundBank() {
        if (!IsAudioDeviceReady()) return;
        for (const auto& jump : jumps_) UnloadSound(jump);
        UnloadSound(end_);
        UnloadSound(land_);
        UnloadSound(start_);
        UnloadSound(launch_);
        CloseAudioDevice();
    }

    void start() const { play(start_); }

    void event(RunEvent event, int chain) const {
        if (event == RunEvent::Jump) play(jumps_[std::clamp(chain, 1, 14) - 1]);
        else if (event == RunEvent::Land) play(land_);
        else if (event == RunEvent::LaunchPad) play(launch_);
        else if (event == RunEvent::Fall || event == RunEvent::Obstacle) play(end_);
    }

private:
    static void play(Sound sound) {
        if (sound.frameCount) PlaySound(sound);
    }

    static Sound tone(double from, double to, double duration, double volume, bool triangle = false) {
        constexpr unsigned int rate = 44100;
        std::vector<std::int16_t> pcm(static_cast<std::size_t>(std::round(duration * rate)));
        double phase = 0;
        for (std::size_t i = 0; i < pcm.size(); ++i) {
            const auto fraction = static_cast<double>(i) / pcm.size();
            const auto wave = triangle ? 1 - 4 * std::abs(phase - 0.5) : 2 * phase - 1;
            const auto gain = volume * std::pow(0.001 / volume, fraction);
            pcm[i] = static_cast<std::int16_t>(wave * gain * 32767);
            phase += from * std::pow(to / from, fraction) / rate;
            phase -= std::floor(phase);
        }
        return LoadSoundFromWave({static_cast<unsigned int>(pcm.size()), rate, 16, 1, pcm.data()});
    }

    Sound start_{}, launch_{}, land_{}, end_{};
    std::array<Sound, 14> jumps_{};
};

class Game {
public:
    void run() {
        while (!quit_ && !WindowShouldClose()) {
            update(std::min(0.07, static_cast<double>(GetFrameTime())));
            BeginDrawing();
            if (isMenu()) {
                const auto theme = screen_ == Screen::FreeRoam ? prefs_.theme : Theme::Acid;
                renderer_.draw(preview_, previewCamera(preview_, previewTime_), prefs_.fov, prefs_.lowRes, theme);
            } else {
                renderer_.draw(*course_, runner_.camera(cameraKick_), prefs_.fov, prefs_.lowRes,
                               runTheme(), flightAtmosphere(), runner_.courseDissolve());
            }

            auto action = Action::None;
            if (settings_) action = drawSettings();
            else if (screen_ == Screen::Running) drawHud();
            else action = drawMenu();
            EndDrawing();
            perform(action);
        }
        keepRecord();
        if (screen_ == Screen::Running) EnableCursor();
    }

private:
    bool isMenu() const { return screen_ <= Screen::FreeRoam; }
    bool isTour() const { return mode_ == GameMode::WorldTour; }
    Theme runTheme() const { return isTour() ? TourThemes[tourStage_] : prefs_.theme; }

    int stageStart() const {
        return isTour() ? static_cast<int>(tourStage_) * TourStageLength : 0;
    }

    int distance() const {
        return stageStart() + static_cast<int>(runner_.bestDistance());
    }

    int& record() { return isTour() ? prefs_.tourBest : prefs_.best[recordIndex_]; }

    std::optional<AtmosphereBlend> flightAtmosphere() const {
        const auto flight = runner_.flightProgress();
        const auto progress = flight ? flight : runner_.respawnProgress();
        if (!progress) return std::nullopt;
        const float haze = smoothRamp(0.26, 0.48, *progress) * (1 - smoothRamp(0.54, 0.74, *progress));
        if (!flight) {
            return AtmosphereBlend{respawnTheme_, runTheme(), smoothRamp(0.50, 0.74, *progress), haze};
        }
        const auto from = *progress >= 0.5 ? tourStage_ - 1 : tourStage_;
        const float amount = smoothRamp(0.10, 0.50, *progress);
        return AtmosphereBlend{TourThemes[from], TourThemes[from + 1], amount, haze};
    }

    void setScreen(Screen screen) {
        screen_ = screen;
        if (screen == Screen::FreeRoam) ui_.focus(5);
        else if (screen == Screen::Play || screen == Screen::Singleplayer) ui_.focus(1);
        else ui_.focus(0);
    }

    void keepRecord() {
        if (!course_) return;
        const int current = distance();
        if (current > record()) {
            record() = current;
            prefs_.save();
        }
    }

    void resume() {
        accumulator_ = 0;
        runner_.clearJump();
        setScreen(Screen::Running);
        ignoreMouse_ = true;
        DisableCursor();
        if (prefs_.sound) sounds_.start();
    }

    void newRun(GameMode mode) {
        keepRecord();
        renderer_.clearCourse();
        mode_ = mode;
        tourStage_ = 0;
        if (isTour()) {
            for (auto& seed : tourSeeds_) seed = seeds_();
            course_.emplace(tourSeeds_.front(), CourseLayout::TourStage);
        } else {
            course_.emplace(seeds_(), prefs_.map);
        }
        recordIndex_ = prefs_.map.recordIndex();
        runner_ = Runner{};
        cameraKick_ = 0;
        resume();
    }

    void leaveRun(Screen next) {
        keepRecord();
        runner_.clearJump();
        setScreen(next);
        EnableCursor();
    }

    void openTourStage(std::size_t stage) {
        tourStage_ = stage;
        renderer_.clearCourse();
        course_.emplace(tourSeeds_[stage], CourseLayout::TourStage);
    }

    void beginRespawn(bool obstacleHit) {
        keepRecord();
        respawnTarget_ = std::max(0.0, stageStart() + runner_.position() - RespawnDistance);
        respawnTheme_ = runTheme();
        runner_.beginRespawn(obstacleHit);
        cameraKick_ = 0;
    }

    void respawn() {
        if (isTour()) {
            const auto stage = static_cast<std::size_t>(respawnTarget_ / TourStageLength);
            if (stage != tourStage_) openTourStage(stage);
        }
        runner_.respawnAt(*course_, respawnTarget_ - stageStart());
    }

    void perform(Action action) {
        switch (action) {
            case Action::None: break;
            case Action::Play: setScreen(Screen::Play); break;
            case Action::Singleplayer: setScreen(Screen::Singleplayer); break;
            case Action::FreeRoam: setScreen(Screen::FreeRoam); break;
            case Action::Main:
                renderer_.clearCourse();
                course_.reset();
                setScreen(Screen::Main);
                break;
            case Action::Back:
                if (screen_ == Screen::FreeRoam) setScreen(Screen::Singleplayer);
                else if (screen_ == Screen::Singleplayer) setScreen(Screen::Play);
                else if (screen_ == Screen::Play) setScreen(Screen::Main);
                break;
            case Action::Start: newRun(GameMode::FreeRoam); break;
            case Action::StartTour: newRun(GameMode::WorldTour); break;
            case Action::Restart: newRun(mode_); break;
            case Action::Resume: resume(); break;
            case Action::Settings:
                settings_ = true;
                controls_ = false;
                ui_.focus(0);
                break;
            case Action::Done:
                settings_ = false;
                setScreen(screen_);
                break;
            case Action::Quit: quit_ = true; break;
        }
    }

    void update(double dt) {
        if (IsKeyPressed(KEY_F11)) ToggleFullscreen();
        if (settings_) {
            if (IsKeyPressed(KEY_ESCAPE)) perform(Action::Done);
            return;
        }
        if (isMenu()) {
            previewTime_ += dt;
            if (IsKeyPressed(KEY_ESCAPE) && !ui_.dismissDropdown()) perform(Action::Back);
            return;
        }
        if (screen_ == Screen::Running && (IsKeyPressed(KEY_ESCAPE) || !IsWindowFocused())) {
            leaveRun(Screen::Paused);
            return;
        }
        if (IsKeyPressed(KEY_R) && IsWindowFocused()) {
            newRun(mode_);
            return;
        }
        if (screen_ != Screen::Running) return;

        const auto mouse = GetMouseDelta();
        if (!ignoreMouse_) runner_.look(mouse.x * 0.00235, mouse.y * 0.00235);
        ignoreMouse_ = false;
        const auto turn = IsKeyDown(KEY_RIGHT) - IsKeyDown(KEY_LEFT);
        const auto tilt = IsKeyDown(KEY_DOWN) - IsKeyDown(KEY_UP);
        runner_.look(turn * dt * 1.55, tilt * dt * 1.2);

        const auto forward = IsKeyDown(KEY_W) - IsKeyDown(KEY_S);
        const auto strafe = IsKeyDown(KEY_D) - IsKeyDown(KEY_A);
        if (IsKeyPressed(KEY_SPACE)) runner_.bufferJump();
        accumulator_ += dt;
        while (accumulator_ >= FixedStep && screen_ == Screen::Running) {
            accumulator_ -= FixedStep;
            const auto event = runner_.step(*course_, FixedStep, forward, strafe, IsKeyDown(KEY_SPACE));
            if (event == RunEvent::Obstacle || event == RunEvent::Fall) {
                beginRespawn(event == RunEvent::Obstacle);
            } else if (event == RunEvent::LaunchPad) {
                if (tourStage_ + 1 < TourThemes.size()) {
                    runner_.launch();
                } else {
                    leaveRun(Screen::Finished);
                }
            } else if (event == RunEvent::NextStage) {
                openTourStage(tourStage_ + 1);
            } else if (event == RunEvent::Respawn) {
                respawn();
            } else if (event == RunEvent::Land) {
                cameraKick_ = 0.07 + std::min(1.0, runner_.speed() / (StartSpeed * 2)) * 0.055;
            }
            if (prefs_.sound) sounds_.event(event, runner_.chain());
        }
        cameraKick_ *= std::exp(-15 * dt);
    }

    void drawHud() const {
        const float width = static_cast<float>(GetScreenWidth());
        const float center = width / 2;
        const float middle = GetScreenHeight() / 2.0f;
        const int traveled = distance();
        const int speed = static_cast<int>(std::round(runner_.speed() * UnitsPerMeter));
        const int best = std::max(isTour() ? prefs_.tourBest : prefs_.best[recordIndex_], traveled);

        const auto stat = [&](const char* caption, int value, const char* units, float anchor,
                              float alignment, Color tint) {
            const auto captionX = anchor - ui_.width(caption, 11) * alignment;
            ui_.label(caption, captionX + 1, 24, 11, Shadow);
            ui_.label(caption, captionX, 22, 11, Muted);
            const auto* number = TextFormat("%03d", value);
            const auto largeWidth = ui_.width(number, 29);
            const auto start = anchor - (largeWidth + ui_.width(units, 11)) * alignment;
            ui_.label(number, start + 1, 38, 29, Shadow);
            ui_.label(number, start, 36, 29, tint);
            ui_.label(units, start + largeWidth, 50, 11, Muted);
        };
        stat("DISTANCE", traveled, " M", 22, 0, Paper);
        stat("SPEED", speed, " UPS", center, 0.5f, Acid);
        stat("PERSONAL BEST", best, " M", width - 22, 1, Paper);
        const auto* chain = TextFormat("HOP CHAIN %02d", runner_.chain());
        ui_.label(chain, center - ui_.width(chain, 11) / 2, 73, 11, Muted);
        if (isTour()) {
            const auto blend = runner_.flightProgress() ? flightAtmosphere() : std::nullopt;
            const auto* stage = blend ? TextFormat("%s  >  %s", themeName(blend->from), themeName(blend->to))
                : TextFormat("%s  %d/%d  |  %d/%d M", themeName(TourThemes[tourStage_]),
                             static_cast<int>(tourStage_ + 1), static_cast<int>(TourThemes.size()),
                             static_cast<int>(runner_.bestDistance()), TourStageLength);
            const auto x = center - ui_.width(stage, 12) / 2;
            ui_.label(stage, x + 1, 93, 12, Shadow);
            ui_.label(stage, x, 92, 12, Paper);
        }

        DrawRectangleRec({center - 7, middle - 1, 14, 3}, Fade(Ink, 0.8f));
        DrawRectangleRec({center - 1, middle - 7, 3, 14}, Fade(Ink, 0.8f));
        DrawRectangleRec({center - 6, middle, 13, 1}, Paper);
        DrawRectangleRec({center, middle - 6, 1, 13}, Paper);
    }

    Action drawMenu() {
        const int width = GetScreenWidth(), height = GetScreenHeight();
        DrawRectangleGradientH(0, 0, width, height, Color{11, 16, 10, 247}, Color{11, 16, 10, 0});
        DrawRectangleGradientV(0, height * 2 / 3, width, height - height * 2 / 3,
                               Color{10, 13, 7, 0}, Color{10, 13, 7, 110});
        const float x = std::clamp(width * 0.08f, 28.0f, 140.0f);
        const float buttonWidth = std::min(370.0f, width - x * 2);
        const auto button = [&](float y, const char* label, bool primary = false, bool disabled = false) {
            return ui_.button({x, y, buttonWidth, 50}, label, primary, disabled);
        };
        const auto back = [&](float y) { return ui_.textButton({x, y, 86, 32}, "< Back"); };
        const float center = height / 2.0f;
        auto action = Action::None;

        switch (screen_) {
            case Screen::Main: {
                ui_.begin(3);
                const float titleSize = std::clamp(width * 0.095f, 60.0f, 128.0f);
                ui_.heading("VOID", x - 4, center - 90 - titleSize / 2, titleSize, "STEP");
                const auto y = center - 38 + titleSize / 2;
                if (button(y, "Play", true)) action = Action::Play;
                if (button(y + 58, "Settings")) action = Action::Settings;
                if (ui_.textButton({x, y + 116, 72, 32}, "Quit")) action = Action::Quit;
                break;
            }
            case Screen::Play:
            case Screen::Singleplayer: {
                const bool play = screen_ == Screen::Play;
                ui_.begin(play ? 2 : 3);
                if (back(center - 125)) action = Action::Back;
                ui_.heading(play ? "PLAY" : "SINGLEPLAYER", x, center - 87, 54);
                if (button(center - 12, play ? "Singleplayer" : "Free roam", true)) {
                    action = play ? Action::Singleplayer : Action::FreeRoam;
                }
                if (button(center + 46, play ? "Multiplayer" : "World Tour", false, play)) {
                    action = Action::StartTour;
                }
                break;
            }
            case Screen::FreeRoam: {
                ui_.begin(6);
                const float top = center - 190;
                const Rectangle themeBox{x, top + 91, buttonWidth, 43};
                if (back(top)) action = Action::Back;
                ui_.heading("FREE ROAM", x, top + 29, 54);
                ui_.themeDropdown(themeBox, prefs_.theme);
                ui_.label("Map generation", x, top + 151, 14, Muted);
                bool changed = ui_.toggle({x, top + 175, buttonWidth, 43}, "Obstacles", prefs_.map.obstacles);
                changed |= ui_.toggle({x, top + 218, buttonWidth, 43}, "Bends", prefs_.map.bends);
                changed |= ui_.toggle({x, top + 261, buttonWidth, 43}, "Gaps", prefs_.map.gaps);
                if (button(top + 321, "Start run", true)) action = Action::Start;
                changed |= ui_.themeChoices(themeBox, prefs_.theme);
                if (changed) prefs_.save();
                break;
            }
            case Screen::Paused:
            case Screen::Finished: {
                ui_.begin(3);
                const bool paused = screen_ == Screen::Paused;
                ui_.heading(paused ? "PAUSED" : "TOUR COMPLETE", x, center - 131, 54);
                if (!paused) {
                    ui_.label(TextFormat("%d m traveled   |   Longest chain %d",
                                         distance(), runner_.longestChain()),
                              x, center - 65, 14, Muted);
                }
                const auto* primaryLabel = paused ? "Resume" : "Run again";
                if (button(center - 35, primaryLabel, true)) {
                    action = paused ? Action::Resume : Action::Restart;
                }
                if (button(center + 23, "Settings")) action = Action::Settings;
                if (button(center + 81, "Main menu")) action = Action::Main;
                break;
            }
            case Screen::Running: break;
        }
        ui_.end();
        return action;
    }

    Action drawSettings() {
        ui_.begin(7);
        const int width = GetScreenWidth(), height = GetScreenHeight();
        DrawRectangle(0, 0, width, height, Color{9, 12, 8, 194});
        const float panelHeight = controls_ ? 422 : 332;
        const Rectangle panel{(width - 410) / 2.0f, (height - panelHeight) / 2, 410, panelHeight};
        DrawRectangleRec({panel.x + 6, panel.y + 6, panel.width, panel.height}, Shadow);
        DrawRectangleRec(panel, Panel);
        DrawRectangleLinesEx(panel, 1, Color{105, 118, 90, 255});
        const float x = panel.x + 23, y = panel.y + 20, content = panel.width - 46;
        ui_.heading("SETTINGS", x, y, 36);
        ui_.label("Field of view", x, y + 51, 15);
        const auto* degrees = TextFormat("%d deg", prefs_.fov);
        ui_.label(degrees, x + content - ui_.width(degrees, 14), y + 51, 14, Acid);
        bool changed = ui_.slider({x, y + 72, content, 22}, prefs_.fov, Preferences::MinFov, Preferences::MaxFov);
        ui_.label("Horizontal angle at 4:3", x, y + 100, 11, Muted);
        changed |= ui_.toggle({x, y + 122, content, 39}, "Low-res viewport", prefs_.lowRes);
        if (ui_.toggle({x, y + 161, content, 39}, "Sound", prefs_.sound)) {
            changed = true;
            if (prefs_.sound) sounds_.start();
        }
        if (ui_.textButton({x, y + 204, 140, 28}, controls_ ? "- Controls" : "+ Controls")) {
            controls_ = !controls_;
        }
        auto toolsY = y + 233;
        if (panelHeight > 332) {
            ui_.label("Move / strafe", x, y + 235, 13, Muted);
            ui_.label("W A S D", x + 172, y + 235, 13);
            ui_.label("Look", x, y + 253, 13, Muted);
            ui_.label("Mouse / arrow keys", x + 172, y + 253, 13);
            ui_.label("Bunny-hop", x, y + 271, 13, Muted);
            ui_.label("Hold Space", x + 172, y + 271, 13);
            ui_.label("Pause / restart", x, y + 289, 13, Muted);
            ui_.label("Esc / R", x + 172, y + 289, 13);
            ui_.label("Turn in the direction you strafe to build speed.", x, y + 307, 12, Acid);
            toolsY += 90;
        }
        if (ui_.textButton({x, toolsY, 140, 28}, "Reset FOV")) {
            changed |= prefs_.fov != Preferences::DefaultFov;
            prefs_.fov = Preferences::DefaultFov;
        }
        const auto* fullscreen = IsWindowFullscreen() ? "Exit fullscreen" : "Enter fullscreen";
        const auto fullWidth = ui_.width(fullscreen, 14);
        if (ui_.textButton({x + content - fullWidth, toolsY, fullWidth, 28}, fullscreen)) ToggleFullscreen();
        const auto done = ui_.button({x, toolsY + 31, content, 38}, "Done", true);
        if (changed) prefs_.save();
        ui_.end();
        return done ? Action::Done : Action::None;
    }

    Preferences prefs_;
    Renderer renderer_;
    MenuUi ui_;
    SoundBank sounds_;
    Course preview_{PreviewSeed};
    std::optional<Course> course_;
    Runner runner_;
    std::mt19937 seeds_{std::random_device{}()};
    Screen screen_ = Screen::Main;
    GameMode mode_ = GameMode::FreeRoam;
    std::array<std::uint32_t, TourThemes.size()> tourSeeds_{};
    Theme respawnTheme_ = Theme::Acid;
    double respawnTarget_ = 0;
    double previewTime_ = 0, accumulator_ = 0, cameraKick_ = 0;
    int recordIndex_ = 0;
    std::size_t tourStage_ = 0;
    bool settings_ = false, controls_ = false, ignoreMouse_ = false, quit_ = false;
};

} // namespace
} // namespace voidstep

int main() {
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI);
    InitWindow(1120, 680, "Voidstep");
    if (!IsWindowReady()) return 1;

    SetWindowMinSize(640, 450);
    SetExitKey(KEY_NULL);
    SetTargetFPS(120);
    {
        voidstep::Game game;
        game.run();
    }
    CloseWindow();
    return 0;
}
