#include "renderer.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace voidstep {
namespace {

constexpr auto WorldVertex = R"glsl(#version 330
    in vec3 vertexPosition;
    in vec2 vertexTexCoord;
    in vec2 vertexTexCoord2;
    in vec4 vertexColor;
    uniform mat4 mvp;
    out vec2 uv;
    out vec3 tint;
    out float depth;
    flat out float tile;

    void main() {
        gl_Position = mvp * vec4(vertexPosition, 1.0);
        uv = vertexTexCoord;
        tile = vertexTexCoord2.x;
        tint = vertexColor.rgb * vertexTexCoord2.y;
        depth = gl_Position.w;
    }
)glsl";

constexpr auto WorldFragment = R"glsl(#version 330
    uniform sampler2D texture0;
    in vec2 uv;
    in vec3 tint;
    in float depth;
    flat in float tile;
    out vec4 finalColor;

    void main() {
        vec2 texel = floor(fract(uv) * 32.0) + 0.5;
        vec2 atlas = vec2((tile * 32.0 + texel.x) / 256.0, texel.y / 32.0);
        vec3 color = tint * texture(texture0, atlas).rgb;
        float fog = 1.0 - exp(-max(0.0, depth - 5.0) * 0.015);
        vec3 air = mix(vec3(0.33, 0.37, 0.22), vec3(0.47, 0.48, 0.29), clamp(depth / 115.0, 0.0, 1.0));
        color = mix(color, air, fog * 0.91);
        float dither = mod(gl_FragCoord.x, 2.0) * 0.022 + mod(gl_FragCoord.y, 2.0) * 0.010;
        finalColor = vec4(floor((color + dither) * 34.0) / 34.0, 1.0);
    }
)glsl";

constexpr auto SkyFragment = R"glsl(#version 330
    uniform vec2 resolution;
    uniform vec2 skyView;
    out vec4 finalColor;

    void main() {
        vec2 screen = gl_FragCoord.xy / resolution * 2.0 - 1.0;
        float height = screen.y - skyView.x;
        float lateral = screen.x * resolution.x / resolution.y + skyView.y * 0.65;
        float haze = exp(-abs(height) * 2.7);
        vec3 abyss = mix(vec3(0.085, 0.106, 0.079), vec3(0.14, 0.16, 0.107), step(0.0, height));
        vec3 sky = mix(abyss, vec3(0.37, 0.40, 0.24), haze);
        sky += vec3(0.20, 0.19, 0.095) * exp(-length(vec2(lateral - 0.48, (height - 0.10) * 1.65)) * 2.6);
        float dither = mod(gl_FragCoord.x, 2.0) * 0.020 + mod(gl_FragCoord.y, 2.0) * 0.012;
        finalColor = vec4(floor((sky + dither) * 32.0) / 32.0, 1.0);
    }
)glsl";

constexpr auto FilmFragment = R"glsl(#version 330
    uniform vec2 resolution;
    out vec4 finalColor;

    void main() {
        vec2 offset = (gl_FragCoord.xy / resolution - vec2(0.55, 0.51)) * 1.4;
        float edges = smoothstep(0.43, 1.0, length(offset));
        finalColor = vec4(0.027, 0.035, 0.016, edges * 0.5);
    }
)glsl";

enum class Tile { Floor, Steel, Hazard, Concrete, Light, Paint, Grating };

struct Tint {
    double r, g, b;
};

constexpr Tint Deck{0.56, 0.60, 0.46};
constexpr Tint Frame{0.34, 0.39, 0.29};
constexpr Tint Track{0.68, 0.73, 0.50};
constexpr Tint Light{0.86, 0.99, 0.42};
constexpr Tint Bunker{0.39, 0.43, 0.33};
constexpr Tint Dark{0.26, 0.31, 0.25};
constexpr Tint Hazard{1.0, 0.88, 0.59};
constexpr Tint Amber{1.0, 0.53, 0.19};

Texture2D makeAtlas() {
    Random random(252);
    constexpr int width = 256;
    constexpr int height = 32;
    std::array<Color, width * height> pixels{};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int u = x % 32;
            const auto noise = (random.next() - 0.5) * 44;
            double value = 214 + noise;
            Tint tint{1, 1, 1};
            switch (static_cast<Tile>(x / 32)) {
                case Tile::Floor: {
                    const bool seam = u == 0 || y == 0;
                    const bool rim = u == 1 || y == 1;
                    const bool bolt = (u == 4 || u == 27) && (y == 4 || y == 27);
                    value = seam ? 60 + noise : rim ? 242 + noise : bolt ? 76 : 174 + noise;
                    if (u > 7 && u < 25 && y > 12 && y < 19 && (u + y) % 6 == 0) value -= 25;
                    break;
                }
                case Tile::Steel: {
                    const bool seam = y < 2 || u == 0;
                    value = seam ? 77 + noise : (y == 2 || u == 1) ? 232 + noise : 173 + noise;
                    if ((u == 4 || u == 27) && (y == 5 || y == 26)) value = 244;
                    break;
                }
                case Tile::Hazard: {
                    const bool stripe = (u + y) % 16 < 8;
                    value = stripe ? 214 + noise : 34 + noise * 0.37;
                    tint = stripe ? Tint{1, 0.78, 0.28} : Tint{0.60, 0.69, 0.60};
                    if (y == 0 || y == 31) value *= 0.48;
                    break;
                }
                case Tile::Concrete: value = 177 + noise * 1.4 - ((u * 3 + y) % 21 < 2 ? 19 : 0); break;
                case Tile::Light: value = y < 3 || y > 28 ? 154 : 255; break;
                case Tile::Paint: value = 237 + noise * 0.52; break;
                case Tile::Grating: value = u % 8 < 2 || y % 8 < 2 ? 176 + noise : 53 + noise; break;
                default: break;
            }
            const auto channel = [value](double multiplier) {
                return static_cast<unsigned char>(std::clamp(value * multiplier, 0.0, 255.0));
            };
            pixels[y * width + x] = {channel(tint.r), channel(tint.g), channel(tint.b), 255};
        }
    }
    auto atlas = LoadTextureFromImage({pixels.data(), width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    SetTextureFilter(atlas, TEXTURE_FILTER_POINT);
    SetTextureWrap(atlas, TEXTURE_WRAP_CLAMP);
    return atlas;
}

struct Point {
    double x, y, z;
};

class MeshBuilder {
public:
    explicit MeshBuilder(const Segment& segment) : segment_(&segment) {}
    void useWorldAxes() { segment_ = nullptr; }

    void face(std::initializer_list<Point> points, Tint tint, Tile tile,
              float u = 1, float v = 1, float shade = 1) {
        constexpr int indices[] = {0, 1, 2, 0, 2, 3};
        const Vector2 uv[] = {{0, 0}, {u, 0}, {u, v}, {0, v}};
        const Color color{channel(tint.r), channel(tint.g), channel(tint.b), 255};
        const int count = points.size() == 4 ? 6 : 3;
        for (int i = 0; i < count; ++i) {
            const auto index = indices[i];
            const auto& point = points.begin()[index];
            const auto [x, z] = segment_ ? segment_->relativePoint(point.x, point.z)
                                         : TrackPoint{point.x, point.z};
            // Reflect the X axis to match raylib's right-handed camera.
            positions_.insert(positions_.end(), {static_cast<float>(-x), static_cast<float>(point.y),
                                                 static_cast<float>(z)});
            uvs_.insert(uvs_.end(), {uv[index].x, uv[index].y});
            tiles_.insert(tiles_.end(), {static_cast<float>(tile), shade});
            colors_.insert(colors_.end(), {color.r, color.g, color.b, color.a});
        }
    }

    void box(double x, double y, double z, double width, double height, double depth, Tint tint,
             Tile side) {
        box(x, y, z, width, height, depth, tint, side, side);
    }

    void box(double x, double y, double z, double width, double height, double depth, Tint tint,
             Tile side, Tile top, double tiles = 2) {
        const auto left = x - width / 2, right = x + width / 2;
        const auto back = z - depth / 2, front = z + depth / 2, bottom = y - height;
        const Point a{left, y, back}, b{right, y, back}, c{right, y, front}, d{left, y, front};
        const Point e{left, bottom, back}, f{right, bottom, back};
        const Point g{right, bottom, front}, h{left, bottom, front};
        const auto repeat = [tiles](double size) { return static_cast<float>(std::max(1.0, std::round(size / tiles))); };
        const auto across = repeat(width), along = repeat(depth), down = repeat(height);
        face({a, b, c, d}, tint, top, across, along, 1.13f);
        face({e, f, b, a}, tint, side, across, down, 0.74f);
        face({h, g, c, d}, tint, side, across, down, 0.57f);
        face({e, h, d, a}, tint, side, along, down, 0.62f);
        face({f, g, c, b}, tint, side, along, down, 0.84f);
        face({e, f, g, h}, tint, side, across, along, 0.38f);
    }

    Mesh upload() const {
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(positions_.size() / 3);
        mesh.triangleCount = mesh.vertexCount / 3;
        mesh.vertices = copy(positions_);
        mesh.texcoords = copy(uvs_);
        mesh.texcoords2 = copy(tiles_);
        mesh.colors = copy(colors_);
        UploadMesh(&mesh, false);
        return mesh;
    }

private:
    static unsigned char channel(double value) {
        return static_cast<unsigned char>(std::round(value * 255));
    }

    template<typename T>
    static T* copy(const std::vector<T>& values) {
        auto* storage = static_cast<T*>(MemAlloc(static_cast<unsigned int>(values.size() * sizeof(T))));
        std::copy(values.begin(), values.end(), storage);
        return storage;
    }

    const Segment* segment_;
    std::vector<float> positions_, uvs_, tiles_;
    std::vector<unsigned char> colors_;
};

Mesh buildSegment(const Segment& segment, std::uint32_t seed) {
    MeshBuilder mesh(segment);
    Random random(seed ^ ((static_cast<std::uint32_t>(segment.id) + 1) * 89531u));
    const auto id = segment.id;
    const auto y = segment.y;
    const auto width = segment.width;
    const auto length = segment.length;
    const bool curved = segment.turn != 0;
    const auto center = length / 2;
    const auto strip = [&](double x, double topY, double stripWidth, double height, double depth,
                           Tint color, Tile side, Tile top) {
        const int pieces = curved ? static_cast<int>(std::ceil(depth / 1.45)) : 1;
        const auto span = depth / pieces;
        for (int i = 0; i < pieces; ++i) {
            mesh.box(x, topY, center - depth / 2 + (i + 0.5) * span,
                     stripWidth, height, span, color, side, top);
        }
    };

    strip(0, y - 0.2, width - 0.22, 1.64, length - 0.22, Frame, Tile::Steel, Tile::Steel);
    strip(0, y - 1.48, width - 0.78, 1.09, length - 1, Dark, Tile::Steel, Tile::Steel);
    strip(0, y, width, 0.29, length, Deck, Tile::Steel, Tile::Floor);
    mesh.box(0, y - 0.54, 0.09, width * 0.71, 0.26, 0.16, Track, Tile::Hazard);
    mesh.box(0, y - 0.54, length - 0.09, width * 0.71, 0.26, 0.16, Track, Tile::Hazard);

    for (const int side : {-1, 1}) {
        const auto edge = side * (width / 2 - 0.25);
        strip(edge, y + 0.027, 0.085, 0.03, length - 0.2, Track, Tile::Paint, Tile::Paint);
        const auto spacing = curved ? 1.95 : 3.05;
        for (double lamp = 0.7; lamp < length - 0.55; lamp += spacing) {
            mesh.box(edge, y + 0.035, lamp, 0.37, 0.08, 0.68, Dark, Tile::Steel);
            mesh.box(edge, y + 0.051, lamp, 0.17, 0.025, 0.49, Light, Tile::Light);
        }
        for (double rib = 0.58; rib < length - 0.35; rib += 2.75) {
            mesh.box(side * (width / 2 - 0.04), y - 0.3, rib, 0.29, 1.27, 0.25, Deck, Tile::Steel);
        }
    }

    const auto markerColor = curved ? Light : Track;
    const auto markerSpacing = curved ? 3.2 : 5;
    for (double at = 2.2; at < length - 1; at += markerSpacing) {
        const auto top = y + 0.012;
        mesh.face({{-0.46, top, at - 0.22}, {0.46, top, at - 0.22}, {0, top, at + 0.23}},
                  markerColor, Tile::Paint);
        mesh.face({{-0.12, top, at - 0.55}, {0.12, top, at - 0.55},
                   {0.12, top, at - 0.22}, {-0.12, top, at - 0.22}}, markerColor, Tile::Paint);
    }

    for (int i = 0; i < segment.obstacleCount; ++i) {
        const auto& [x, z, w, height, depth] = segment.obstacles[i];
        const auto top = y + height;
        mesh.box(x, top - 0.10, z, w, height - 0.10, depth, Frame, Tile::Steel);
        mesh.box(x, top, z, w, 0.21, depth + 0.01, Hazard, Tile::Hazard, Tile::Grating, 0.85);
        mesh.box(x, top - 0.25, z, w * 0.94, 0.21, depth + 0.04, Hazard, Tile::Hazard, Tile::Grating, 0.85);
        for (const int side : {-1, 1}) {
            mesh.box(x + side * (w / 2 - 0.15), top + 0.02, z - depth / 2,
                     0.18, 0.09, 0.12, Amber, Tile::Light);
        }
    }

    if (id % 5 == 2) {
        const auto z = center - 2;
        mesh.box(0, y + 9.1, z, width + 9.5, 1.05, 1.45, Frame, Tile::Steel);
        mesh.box(0, y + 8.15, z - 0.76, width + 3.6, 0.19, 0.18, Track, Tile::Steel);
        for (const int side : {-1, 1}) {
            const auto edge = side * (width / 2 + 3);
            mesh.box(edge, y + 9.1, z, 1.8, 29, 2, Bunker, Tile::Steel);
            mesh.box(edge, y + 3.4, z - 1.04, 0.28, 2.8, 0.15, Light, Tile::Light);
        }
    }

    mesh.useWorldAxes();
    for (const int side : {-1, 1}) {
        const auto [baseX, baseZ] = segment.relativePoint(0, center + (random.next() - 0.5) * length);
        const auto x = baseX + side * (23 + random.next() * 10);
        const auto top = -3 + random.next() * 26;
        const auto towerWidth = 2 + random.next() * 5;
        const auto towerDepth = 2.7 + random.next() * 3;
        mesh.box(x, top, baseZ, towerWidth, top + 18, towerDepth, Bunker, Tile::Concrete, Tile::Concrete, 3);
        mesh.box(x, top - 0.26, baseZ, towerWidth + 0.7, 0.8, 5.4, Frame, Tile::Steel);
        if (top > 1.5) {
            for (int led = 0; led < 4; ++led) {
                mesh.box(x + towerWidth * (led * 0.2 - 0.3), top - 1.3, baseZ - 2.59,
                         0.28, 0.19, 0.10, Light, Tile::Light);
            }
        }
        const auto farX = baseX + side * (39 + random.next() * 27);
        const auto farTop = 5 + random.next() * 28;
        const auto farZ = baseZ + random.next() * 10;
        const auto farWidth = 4 + random.next() * 7;
        const auto farDepth = 3 + random.next() * 8;
        mesh.box(farX, farTop, farZ, farWidth, farTop + 21, farDepth, Dark, Tile::Concrete, Tile::Concrete, 4);
    }

    if (id == 0) {
        mesh.box(-10.1, 7.3, 18.2, 2.35, 23, 3.4, Dark, Tile::Steel);
        mesh.box(11.8, 11.5, 31.2, 3.1, 28, 4.3, Bunker, Tile::Concrete);
        mesh.box(11.8, 6.4, 28.98, 1.75, 0.26, 0.13, Light, Tile::Light);
    }
    return mesh.upload();
}

} // namespace

Renderer::Renderer()
    : world_(LoadMaterialDefault()), atlas_(makeAtlas()),
      sky_(LoadShaderFromMemory(nullptr, SkyFragment)), film_(LoadShaderFromMemory(nullptr, FilmFragment)) {
    world_.shader = LoadShaderFromMemory(WorldVertex, WorldFragment);
    world_.maps[MATERIAL_MAP_DIFFUSE].texture = atlas_;
    skyView_ = GetShaderLocation(sky_, "skyView");
    skyResolution_ = GetShaderLocation(sky_, "resolution");
    filmResolution_ = GetShaderLocation(film_, "resolution");
    rlSetClipPlanes(0.12, 120);
}

Renderer::~Renderer() {
    clearCourse();
    if (lowRes_.id) UnloadRenderTexture(lowRes_);
    UnloadShader(film_);
    UnloadShader(sky_);
    // UnloadMaterial releases its custom shader and texture along with its maps.
    UnloadMaterial(world_);
}

void Renderer::clearCourse() {
    for (const auto& entry : chunks_) UnloadMesh(entry.second);
    chunks_.clear();
    course_ = nullptr;
}

void Renderer::updateChunks(const Course& course) {
    if (course_ != &course) {
        clearCourse();
        course_ = &course;
    }
    const auto first = course.segments().front().id;
    for (auto entry = chunks_.begin(); entry != chunks_.end();) {
        if (entry->first < first) {
            UnloadMesh(entry->second);
            entry = chunks_.erase(entry);
        } else {
            ++entry;
        }
    }
    for (const auto& segment : course.segments()) {
        if (!chunks_.contains(segment.id)) {
            chunks_.emplace(segment.id, buildSegment(segment, course.seed()));
        }
    }
}

void Renderer::drawScene(const Course& course, View view, float verticalFov, int width, int height,
                         int pixelWidth, int pixelHeight) {
    ClearBackground(Color{30, 39, 27, 255});
    const Vector2 resolution{static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)};
    const Vector2 skyView{static_cast<float>(-std::tan(view.pitch) / std::tan(verticalFov * Pi / 360)),
                         static_cast<float>(view.yaw)};
    BeginShaderMode(sky_);
    SetShaderValue(sky_, skyResolution_, &resolution, SHADER_UNIFORM_VEC2);
    SetShaderValue(sky_, skyView_, &skyView, SHADER_UNIFORM_VEC2);
    DrawRectangle(0, 0, width, height, WHITE);
    EndShaderMode();

    const auto cosPitch = std::cos(view.pitch);
    const Camera3D camera{
        {0, 0, 0},
        {static_cast<float>(-std::sin(view.yaw) * cosPitch), static_cast<float>(std::sin(view.pitch)),
         static_cast<float>(std::cos(view.yaw) * cosPitch)},
        {0, 1, 0}, verticalFov, CAMERA_PERSPECTIVE
    };

    BeginMode3D(camera);
    rlDisableBackfaceCulling();
    for (const auto& segment : course.segments()) {
        const auto transform = MatrixTranslate(static_cast<float>(view.x - segment.x),
                                               static_cast<float>(-view.y),
                                               static_cast<float>(segment.z - view.z));
        DrawMesh(chunks_.at(segment.id), world_, transform);
    }
    rlEnableBackfaceCulling();
    EndMode3D();
}

void Renderer::draw(const Course& course, View view, int horizontalFov, bool lowRes) {
    const int width = GetScreenWidth(), height = GetScreenHeight();
    const int pixelWidth = GetRenderWidth(), pixelHeight = GetRenderHeight();
    if (width <= 0 || height <= 0 || pixelWidth <= 0 || pixelHeight <= 0) return;

    updateChunks(course);
    const auto verticalFov = static_cast<float>(2 * std::atan(std::tan(horizontalFov * Pi / 360) * 0.75) * 180 / Pi);
    if (lowRes) {
        const auto aspect = static_cast<double>(width) / height;
        int targetWidth = aspect >= 1.15 ? 480 : 320;
        int targetHeight = static_cast<int>(std::round(targetWidth / aspect));
        if (targetHeight > 420) {
            targetHeight = 420;
            targetWidth = static_cast<int>(std::round(420 * aspect));
        }
        if (lowRes_.texture.width != targetWidth || lowRes_.texture.height != targetHeight) {
            if (lowRes_.id) UnloadRenderTexture(lowRes_);
            lowRes_ = LoadRenderTexture(targetWidth, targetHeight);
            if (lowRes_.id) SetTextureFilter(lowRes_.texture, TEXTURE_FILTER_POINT);
        }
    } else if (lowRes_.id) {
        UnloadRenderTexture(lowRes_);
        lowRes_ = {};
    }

    if (lowRes_.id) {
        const auto targetWidth = lowRes_.texture.width, targetHeight = lowRes_.texture.height;
        BeginTextureMode(lowRes_);
        drawScene(course, view, verticalFov, targetWidth, targetHeight, targetWidth, targetHeight);
        EndTextureMode();
        DrawTexturePro(lowRes_.texture, {0, 0, static_cast<float>(targetWidth), -static_cast<float>(targetHeight)},
                       {0, 0, static_cast<float>(width), static_cast<float>(height)}, {0, 0}, 0, WHITE);
    } else {
        drawScene(course, view, verticalFov, width, height, pixelWidth, pixelHeight);
    }

    const Vector2 resolution{static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)};
    BeginShaderMode(film_);
    SetShaderValue(film_, filmResolution_, &resolution, SHADER_UNIFORM_VEC2);
    DrawRectangle(0, 0, width, height, WHITE);
    EndShaderMode();
}

} // namespace voidstep
