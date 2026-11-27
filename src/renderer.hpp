#pragma once

#include "course.hpp"

#include <raylib.h>
#include <unordered_map>

namespace voidstep {

class Renderer {
public:
    Renderer();
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void draw(const Course& course, View view, int horizontalFov, bool lowRes);
    void clearCourse();

private:
    void updateChunks(const Course& course);
    void drawScene(const Course& course, View view, float verticalFov, int width, int height,
                   int pixelWidth, int pixelHeight);

    Material world_{};
    Texture2D atlas_{};
    Shader sky_{};
    Shader film_{};
    int skyView_ = -1;
    int skyResolution_ = -1;
    int filmResolution_ = -1;
    RenderTexture2D lowRes_{};
    const Course* course_ = nullptr;
    std::unordered_map<int, Mesh> chunks_;
};

} // namespace voidstep
