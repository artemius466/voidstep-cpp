#pragma once

#include "course.hpp"
#include "theme.hpp"

#include <raylib.h>
#include <optional>
#include <unordered_map>

namespace voidstep {

struct AtmosphereBlend {
    Theme from, to;
    float amount, haze;
};

class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void draw(const Course& course, View view, int horizontalFov, bool lowRes, Theme theme,
              std::optional<AtmosphereBlend> blend = std::nullopt, float dissolve = 0);
    void clearCourse();

private:
    void updateChunks(const Course& course, Theme theme);
    void drawScene(const Course& course, View view, float verticalFov, int width, int height,
                   int pixelWidth, int pixelHeight, const std::optional<AtmosphereBlend>& blend,
                   float dissolve);

    Material world_{};
    Texture2D atlas_{};
    Shader sky_{};
    Shader film_{};
    int fogColors_ = -1;
    int fogDensity_ = -1;
    int dissolve_ = -1;
    int skyColors_ = -1;
    int skyView_ = -1;
    int skyResolution_ = -1;
    int filmResolution_ = -1;
    RenderTexture2D lowRes_{};
    const Course* course_ = nullptr;
    Theme theme_ = Theme::Acid;
    std::unordered_map<int, Mesh> chunks_;
};

} // namespace voidstep
