#include "renderer.hpp"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <vector>

namespace voidstep {
namespace {

constexpr auto WorldVertex = R"glsl(#version 330
    in vec3 vertexPosition;
    in vec3 vertexNormal;
    in vec2 vertexTexCoord;
    in vec2 vertexTexCoord2;
    in vec4 vertexColor;
    uniform mat4 mvp;
    out vec2 uv;
    out vec3 tint;
    out vec3 trackPosition;
    out float depth;
    flat out float tile;
    flat out uint objectId;

    void main() {
        gl_Position = mvp * vec4(vertexPosition, 1.0);
        uv = vertexTexCoord;
        tile = vertexTexCoord2.x;
        objectId = uint(round(vertexColor.a * 255.0));
        trackPosition = vertexNormal;
        tint = vertexColor.rgb * vertexTexCoord2.y;
        depth = gl_Position.w;
    }
)glsl";

constexpr auto WorldFragment = R"glsl(#version 330
    uniform sampler2D texture0;
    uniform vec3 fogColors[2];
    uniform float fogDensity;
    uniform float dissolve;
    in vec2 uv;
    in vec3 tint;
    in vec3 trackPosition;
    in float depth;
    flat in float tile;
    flat in uint objectId;
    out vec4 finalColor;

    void main() {
        if (dissolve > 0.0 && objectId != 0u) {
            if (dissolve >= 1.0) discard;
            // Use five texels of a standard 32-texel, two-unit tile.
            uvec3 cell = uvec3(ivec3(floor(trackPosition / 0.3125 + 0.37)));
            uint hash = cell.x * 1597334677u ^ cell.y * 3812015801u ^ cell.z * 2798796415u
                      ^ objectId * 3266489917u;
            hash = (hash ^ (hash >> 16u)) * 2246822519u;
            hash ^= hash >> 13u;
            if (float(hash & 65535u) / 65536.0 < dissolve) discard;
        }
        vec2 texel = floor(fract(uv) * 32.0) + 0.5;
        vec2 tileOrigin = vec2(mod(tile, 8.0), floor(tile / 8.0)) * 32.0;
        vec2 atlas = (tileOrigin + texel) / vec2(256.0, 64.0);
        vec3 color = tint * texture(texture0, atlas).rgb;
        float fog = 1.0 - exp(-max(0.0, depth - 5.0) * fogDensity);
        vec3 air = mix(fogColors[0], fogColors[1], clamp(depth / 115.0, 0.0, 1.0));
        color = mix(color, air, fog * 0.91);
        float dither = mod(gl_FragCoord.x, 2.0) * 0.022 + mod(gl_FragCoord.y, 2.0) * 0.010;
        finalColor = vec4(floor((color + dither) * 34.0) / 34.0, 1.0);
    }
)glsl";

constexpr auto SkyFragment = R"glsl(#version 330
    uniform vec2 resolution;
    uniform vec2 skyView;
    uniform vec3 skyColors[4];
    in vec4 fragColor;
    out vec4 finalColor;

    void main() {
        vec2 screen = gl_FragCoord.xy / resolution * 2.0 - 1.0;
        float height = screen.y - skyView.x;
        float lateral = screen.x * resolution.x / resolution.y + skyView.y * 0.65;
        float haze = exp(-abs(height) * 2.7);
        vec3 abyss = mix(skyColors[0], skyColors[1], step(0.0, height));
        vec3 sky = mix(abyss, skyColors[2], haze);
        sky += skyColors[3] * exp(-length(vec2(lateral - 0.48, (height - 0.10) * 1.65)) * 2.6);
        float dither = mod(gl_FragCoord.x, 2.0) * 0.020 + mod(gl_FragCoord.y, 2.0) * 0.012;
        finalColor = vec4(floor((sky + dither) * 32.0) / 32.0, fragColor.a);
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

enum class Tile {
    Floor, Steel, Hazard, Concrete, Light, Paint, Grating,
    Asphalt = 8, Panels, Balcony, Stone, Carving, Tower, Sign, Solid
};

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
constexpr Tint Fuchsia{1.0, 0.20, 0.61};

struct Atmosphere {
    Vector3 sky[4]; // Below the horizon, above it, horizon haze, and glow.
    Vector3 fog[2];
    float density;
};

constexpr Atmosphere Atmospheres[] = {
    {{{0.085f, 0.106f, 0.079f}, {0.14f, 0.16f, 0.107f}, {0.37f, 0.40f, 0.24f}, {0.20f, 0.19f, 0.095f}},
     {{0.33f, 0.37f, 0.22f}, {0.47f, 0.48f, 0.29f}}, 0.015f},
    {{{0.24f, 0.28f, 0.29f}, {0.46f, 0.53f, 0.57f}, {0.64f, 0.67f, 0.66f}, {0.12f, 0.11f, 0.09f}},
     {{0.44f, 0.49f, 0.50f}, {0.64f, 0.67f, 0.66f}}, 0.014f},
    {{{0.10f, 0.18f, 0.15f}, {0.38f, 0.47f, 0.40f}, {0.73f, 0.62f, 0.37f}, {0.35f, 0.24f, 0.10f}},
     {{0.43f, 0.47f, 0.29f}, {0.66f, 0.61f, 0.37f}}, 0.014f},
    {{{0.035f, 0.026f, 0.087f}, {0.043f, 0.047f, 0.14f}, {0.17f, 0.11f, 0.27f}, {0.27f, 0.065f, 0.29f}},
     {{0.12f, 0.10f, 0.25f}, {0.25f, 0.15f, 0.34f}}, 0.012f},
};

Atmosphere blendAtmospheres(Theme theme, const std::optional<AtmosphereBlend>& blend) {
    auto atmosphere = Atmospheres[static_cast<int>(theme)];
    if (blend) {
        const auto& from = Atmospheres[static_cast<int>(blend->from)];
        const auto& to = Atmospheres[static_cast<int>(blend->to)];
        for (std::size_t i = 0; i < std::size(atmosphere.sky); ++i) {
            atmosphere.sky[i] = Vector3Lerp(from.sky[i], to.sky[i], blend->amount);
        }
        for (std::size_t i = 0; i < std::size(atmosphere.fog); ++i) {
            atmosphere.fog[i] = Vector3Lerp(from.fog[i], to.fog[i], blend->amount);
        }
        atmosphere.density = std::lerp(from.density, to.density, blend->amount);
    }
    return atmosphere;
}

struct Surface {
    Tint tint;
    Tile tile;
};

struct TrackStyle {
    Surface frame, underside, deck;
    Surface stripe, lamp, endCap;
    Surface obstacle, obstacleBand, obstacleLight;
    Tile obstacleTop;
};

constexpr TrackStyle Tracks[] = {
    {{Frame, Tile::Steel}, {Dark, Tile::Steel}, {Deck, Tile::Floor},
     {Track, Tile::Paint}, {Light, Tile::Light}, {Track, Tile::Hazard},
     {Frame, Tile::Steel}, {Hazard, Tile::Hazard}, {Amber, Tile::Light}, Tile::Grating},
    {{{0.61, 0.63, 0.61}, Tile::Concrete}, {{0.44, 0.46, 0.44}, Tile::Concrete},
     {{0.65, 0.66, 0.68}, Tile::Asphalt}, {{0.89, 0.86, 0.73}, Tile::Paint},
     {{0.94, 0.79, 0.54}, Tile::Paint}, {{0.74, 0.54, 0.38}, Tile::Steel},
     {{0.76, 0.73, 0.67}, Tile::Concrete}, {{0.68, 0.39, 0.30}, Tile::Paint},
     {{0.96, 0.87, 0.64}, Tile::Paint}, Tile::Concrete},
    {{{0.56, 0.40, 0.24}, Tile::Stone}, {{0.39, 0.30, 0.20}, Tile::Stone},
     {{0.89, 0.70, 0.47}, Tile::Stone}, {{0.29, 0.76, 0.63}, Tile::Paint},
     {{0.42, 0.90, 0.68}, Tile::Carving}, {{0.72, 0.53, 0.32}, Tile::Carving},
     {{0.77, 0.58, 0.34}, Tile::Stone}, {{0.37, 0.68, 0.48}, Tile::Carving},
     {{0.63, 0.87, 0.64}, Tile::Paint}, Tile::Stone},
    {{{0.21, 0.22, 0.37}, Tile::Steel}, {{0.13, 0.14, 0.24}, Tile::Steel},
     {{0.33, 0.32, 0.45}, Tile::Asphalt}, {{0.35, 0.83, 0.94}, Tile::Solid},
     {{0.37, 1.0, 0.94}, Tile::Solid}, {{0.48, 0.35, 0.73}, Tile::Grating},
     {{0.30, 0.22, 0.41}, Tile::Steel}, {{0.86, 0.24, 0.61}, Tile::Light},
     {{0.96, 0.57, 0.85}, Tile::Solid}, Tile::Grating},
};

static_assert(std::size(Atmospheres) == ThemeNames.size() && std::size(Tracks) == ThemeNames.size());

Texture2D makeAtlas() {
    Random random(252);
    constexpr int width = 256;
    constexpr int height = 64;
    std::array<Color, width * height> pixels{};
    for (int row = 0; row < height; ++row) {
        const int y = row % 32;
        for (int x = 0; x < width; ++x) {
            const int u = x % 32;
            const auto noise = (random.next() - 0.5) * 44;
            double value = 214 + noise;
            Tint tint{1, 1, 1};
            switch (const auto tile = static_cast<Tile>(x / 32 + (row / 32) * 8); tile) {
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
                case Tile::Asphalt: {
                    const bool crack = u == (y * 3 / 7 + (y / 5) % 3) && y > 5 && y < 22;
                    value = 171 + noise * 2.0 - (crack ? 35 : 0);
                    break;
                }
                case Tile::Panels:
                case Tile::Balcony: {
                    const bool balcony = tile == Tile::Balcony;
                    const int inset = balcony ? 3 : 8;
                    const int sill = balcony ? 8 : 10;
                    const int head = balcony ? 28 : 25;
                    value = (u == 0 || y == 0 ? 145 : 222) + noise * 0.8;
                    if (y >= sill && y <= head && u >= inset && u < 32 - inset) {
                        const bool frame = u == inset || u == 31 - inset || u == 15 || y == sill || y == head;
                        value = frame ? 242 + noise : (u < 15 && u < inset + 4 ? 127 : 69) + noise * 0.6;
                        tint = frame ? Tint{1, 0.96, 0.87} : Tint{0.83, 0.93, 1};
                    }
                    if (balcony && y >= 3 && y < sill && u > 2 && u < 29) value = 186 + noise;
                    break;
                }
                case Tile::Stone: {
                    const int joint = (u + 8 * (y / 16)) % 16;
                    if (joint < 1 || y % 16 == 0) value = 111 + noise;
                    else value = 219 + noise * 1.25 + (joint == 1 || y % 16 == 1 ? 26 : 0);
                    break;
                }
                case Tile::Carving: {
                    const int corner = std::min(u % 16, 15 - u % 16);
                    const int border = std::min(y, 31 - y);
                    const bool inset = border < 2 || (border >= 7 && border < 9 + corner);
                    value = (inset ? 119 : 230) + noise;
                    break;
                }
                case Tile::Tower: {
                    const int column = u % 8;
                    const int floor = y % 8;
                    const bool glass = column >= 2 && column <= 6 && floor >= 2 && floor <= 5;
                    const bool lit = ((u / 8) * 7 + (y / 8) * 5) % 9 < 4;
                    value = (glass ? (lit ? 248 : 89) : (column == 0 ? 29 : 44)) + noise * 0.35;
                    tint = lit ? Tint{0.79, 0.93, 1} : Tint{0.71, 0.78, 1};
                    break;
                }
                case Tile::Sign: {
                    const bool glyph = (u % 8 >= 2 && u % 8 <= 5 && (y == 8 || y == 15 || y == 23))
                        || (u % 8 == 2 && y > 8 && y < (u % 16 == 2 ? 23 : 16))
                        || (u % 8 == 5 && y >= 15 && y < 23);
                    value = glyph || y <= 2 || y >= 29 ? 255 : 44 + noise * 0.25;
                    break;
                }
                case Tile::Solid: value = 255; break;
                default: break;
            }
            const auto channel = [value](double multiplier) {
                return static_cast<unsigned char>(std::clamp(value * multiplier, 0.0, 255.0));
            };
            pixels[row * width + x] = {channel(tint.r), channel(tint.g), channel(tint.b), 255};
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
    explicit MeshBuilder(const Segment& segment)
        : segment_(&segment),
          objectId_(static_cast<unsigned char>(1u + static_cast<unsigned>(segment.id) * 41u % 253u)) {}
    void useWorldAxes() { segment_ = nullptr; }
    void nextObject() { ++objectId_; }
    void beginScenery() { objectId_ = 0; }

    void face(std::initializer_list<Point> points, Tint tint, Tile tile,
              float u = 1, float v = 1, float shade = 1) {
        constexpr int indices[] = {0, 1, 2, 0, 2, 3};
        const Vector2 uv[] = {{0, 0}, {u, 0}, {u, v}, {0, v}};
        const Color color{channel(tint.r), channel(tint.g), channel(tint.b), objectId_};
        const int count = points.size() == 4 ? 6 : 3;
        for (int i = 0; i < count; ++i) {
            const auto index = indices[i];
            const auto& point = points.begin()[index];
            const auto [x, z] = segment_ ? segment_->relativePoint(point.x, point.z)
                                         : TrackPoint{point.x, point.z};
            // Reflect the X axis to match raylib's right-handed camera.
            positions_.insert(positions_.end(), {static_cast<float>(-x), static_cast<float>(point.y),
                                                 static_cast<float>(z)});
            trackPositions_.insert(trackPositions_.end(), {static_cast<float>(point.x),
                                                           static_cast<float>(point.y),
                                                           static_cast<float>(point.z)});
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
        // The unlit shader uses the normal attribute for coordinates before the track bends.
        mesh.normals = copy(trackPositions_);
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
    unsigned char objectId_;
    std::vector<float> positions_, trackPositions_, uvs_, tiles_;
    std::vector<unsigned char> colors_;
};

void buildLaunchPad(MeshBuilder& mesh, const Segment& segment, const TrackStyle& style) {
    constexpr Tint Signal{0.36, 0.92, 1.0};
    const auto y = segment.y, width = segment.width, length = segment.length;
    const auto center = length / 2;
    mesh.box(0, y, center, width, 0.42, length, style.deck.tint, style.frame.tile, Tile::Grating, 1.6);
    mesh.box(0, y - 0.42, center, width - 0.24, 1.78, length - 0.24, style.frame.tint, style.frame.tile);
    mesh.box(0, y - 2.2, center, width - 1.3, 1.12, length - 1.3, style.underside.tint, Tile::Steel);
    for (const auto side : {-1, 1}) {
        const auto edge = side * (width / 2 - 0.23);
        mesh.box(edge, y + 0.035, center, 0.29, 0.09, length - 0.3, Signal, Tile::Solid);
        for (const auto z : {0.55, length - 0.55}) {
            mesh.box(side * (width / 2 + 0.16), y + 1.4, z, 0.32, 1.8, 0.46, style.frame.tint, Tile::Steel);
            mesh.box(side * (width / 2 + 0.16), y + 1.55, z, 0.34, 0.24, 0.48, Signal, Tile::Solid);
        }
    }
    for (const auto end : {0.16, length - 0.16}) {
        mesh.box(0, y + 0.034, end, width - 0.65, 0.04, 0.29, Signal, Tile::Solid);
    }
    for (const auto z : {3.5, 6.7, 9.9, 13.1}) {
        const auto surface = y + 0.021;
        mesh.face({{-2.5, surface, z - 0.85}, {0, surface, z + 0.66},
                   {0, surface, z + 1.32}, {-2.5, surface, z - 0.19}}, Signal, Tile::Solid);
        mesh.face({{0, surface, z + 0.66}, {2.5, surface, z - 0.85},
                   {2.5, surface, z - 0.19}, {0, surface, z + 1.32}}, Signal, Tile::Solid);
    }
}

void buildTrack(MeshBuilder& mesh, const Segment& segment, Theme theme) {
    const auto& style = Tracks[static_cast<int>(theme)];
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

    strip(0, y - 0.2, width - 0.22, 1.64, length - 0.22, style.frame.tint, style.frame.tile, style.frame.tile);
    strip(0, y - 1.48, width - 0.78, 1.09, length - 1, style.underside.tint,
          style.underside.tile, style.underside.tile);
    strip(0, y, width, 0.29, length, style.deck.tint, style.frame.tile, style.deck.tile);
    for (const auto end : {0.09, length - 0.09}) {
        mesh.box(0, y - 0.54, end, width * 0.71, 0.26, 0.16, style.endCap.tint, style.endCap.tile);
    }

    for (const int side : {-1, 1}) {
        const auto edge = side * (width / 2 - 0.25);
        const bool pink = theme == Theme::Neon && side == 1;
        const auto stripe = pink ? Fuchsia : style.stripe.tint;
        const auto light = pink ? Fuchsia : style.lamp.tint;
        strip(edge, y + 0.027, 0.085, 0.03, length - 0.2, stripe, style.stripe.tile, style.stripe.tile);
        const auto spacing = curved ? 1.95 : 3.05;
        for (double lamp = 0.7; lamp < length - 0.55; lamp += spacing) {
            mesh.box(edge, y + 0.035, lamp, 0.37, 0.08, 0.68, style.underside.tint, style.frame.tile);
            mesh.box(edge, y + 0.051, lamp, 0.17, 0.025, 0.49, light, style.lamp.tile);
        }
        for (double rib = 0.58; rib < length - 0.35; rib += 2.75) {
            mesh.box(side * (width / 2 - 0.04), y - 0.3, rib, 0.29, 1.27, 0.25,
                     style.deck.tint, style.frame.tile);
        }
    }

    const auto markerColor = curved ? style.lamp.tint : style.stripe.tint;
    const auto markerSpacing = curved ? 3.2 : 5;
    for (double at = 2.2; at < length - 1; at += markerSpacing) {
        const auto top = y + 0.012;
        mesh.face({{-0.46, top, at - 0.22}, {0.46, top, at - 0.22}, {0, top, at + 0.23}},
                  markerColor, style.stripe.tile);
        mesh.face({{-0.12, top, at - 0.55}, {0.12, top, at - 0.55},
                   {0.12, top, at - 0.22}, {-0.12, top, at - 0.22}}, markerColor, style.stripe.tile);
    }

    for (int i = 0; i < segment.obstacleCount; ++i) {
        mesh.nextObject();
        const auto& [x, z, w, height, depth] = segment.obstacles[i];
        const auto top = y + height;
        mesh.box(x, top - 0.10, z, w, height - 0.10, depth, style.obstacle.tint, style.obstacle.tile);
        mesh.box(x, top, z, w, 0.21, depth + 0.01, style.obstacleBand.tint,
                 style.obstacleBand.tile, style.obstacleTop, 0.85);
        mesh.box(x, top - 0.25, z, w * 0.94, 0.21, depth + 0.04, style.obstacleBand.tint,
                 style.obstacleBand.tile, style.obstacleTop, 0.85);
        for (const int side : {-1, 1}) {
            mesh.box(x + side * (w / 2 - 0.15), top + 0.02, z - depth / 2,
                     0.18, 0.09, 0.12, style.obstacleLight.tint, style.obstacleLight.tile);
        }
    }
}

void buildAcidScenery(MeshBuilder& mesh, const Segment& segment, Random& random) {
    const auto id = segment.id;
    const auto width = segment.width;
    const auto y = segment.y;
    const auto length = segment.length;
    const auto center = length / 2;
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
}

double roadsideOffset(double desired, double zOffset, double halfWidth, double halfDepth) {
    // Reserve enough space for the deck even if a neighboring segment bends toward the scenery.
    constexpr double maxDeckHalfWidth = 4.6;
    static const double deckClearance = maxDeckHalfWidth / std::cos(MaxCourseHeading) + 0.25;
    static const double slope = std::tan(MaxCourseHeading);
    return std::max(desired, deckClearance + halfWidth + slope * (std::abs(zOffset) + halfDepth));
}

void buildPanelkaScenery(MeshBuilder& mesh, const Segment& segment, Random& random) {
    const auto [x, z] = segment.relativePoint(0, segment.length * 0.5);
    constexpr Tint Concrete{0.78, 0.77, 0.72};
    constexpr Tint PeelingPaint{0.66, 0.68, 0.58};
    constexpr Tint Brick{0.65, 0.48, 0.40};
    constexpr Tint Plinth{0.48, 0.47, 0.43};
    constexpr double ground = -5.5, floor = 2.25;
    for (const int side : {-1, 1}) {
        const auto offset = 23 + random.next() * 5;
        const auto zOffset = (random.next() - 0.5) * 6;
        const auto wallX = x + side * roadsideOffset(offset, zOffset, 3 * floor + 1.4, 2.5 * floor + 0.6);
        const auto wallZ = z + zOffset;
        const int stories = random.next() < 0.6 ? 5 : 9;
        const auto color = side == 1 ? PeelingPaint : Concrete;
        const auto top = ground + stories * floor;
        mesh.box(wallX, top, wallZ, 6 * floor, stories * floor, 5 * floor,
                 color, Tile::Panels, Tile::Concrete, floor);
        mesh.box(wallX, top + 0.30, wallZ, 6 * floor + 0.32, 0.36, 5 * floor + 0.32, Plinth, Tile::Concrete);
        mesh.box(wallX, ground + 0.4, wallZ, 6 * floor + 0.10, 8, 5 * floor + 0.10, Plinth, Tile::Concrete);
        mesh.box(wallX + side * 2.8, top + 0.95, wallZ + 2, 2.5, 0.7, 2, Brick, Tile::Concrete);
        for (const auto bay : {-floor * 1.5, floor * 1.5}) {
            mesh.box(wallX + bay, top - 0.08, wallZ - 2.5 * floor, floor, (stories - 1) * floor, 1.15,
                     Brick, Tile::Balcony, Tile::Concrete, floor);
        }
        const auto innerWall = wallX - side * 3 * floor;
        mesh.box(innerWall, top - floor, wallZ + floor, 1.1, (stories - 1) * floor, floor,
                 color, Tile::Balcony, Tile::Concrete, floor);
        mesh.box(innerWall, ground + 2.25, wallZ, 2.7, 0.28, 2.5, Plinth, Tile::Concrete);
        mesh.box(innerWall - side * 0.08, ground + 2.1, wallZ, 0.22, 2.1, 1.45, Brick, Tile::Steel);

        const auto treeX = x + side * roadsideOffset(11 + random.next() * 3, 1, 1.7, 2);
        const auto treeZ = z + 1;
        const double crown = 1.6 + random.next() * 2.9;
        mesh.box(treeX, crown - 1, treeZ, 0.23, crown - 1 - ground, 0.23, {0.78, 0.78, 0.68}, Tile::Concrete);
        mesh.box(treeX, crown, treeZ, 2.30, 2.65, 2.05, {0.41, 0.48, 0.28}, Tile::Concrete);
        mesh.box(treeX + 0.46, crown - 0.82, treeZ + 0.7, 2.4, 1.55, 2.4, {0.33, 0.41, 0.23}, Tile::Concrete);
        mesh.box(treeX - 0.32, crown + 0.85, treeZ, 1.35, 1.40, 1.45, {0.52, 0.55, 0.33}, Tile::Concrete);
    }
}

void buildTemple(MeshBuilder& mesh, double x, double z, double base, double size) {
    constexpr Tint Limestone{0.87, 0.67, 0.42};
    constexpr Tint Ochre{0.72, 0.48, 0.27};
    constexpr Tint Jade{0.35, 0.64, 0.50};
    constexpr int tiers = 6, steps = tiers * 4;
    const auto rise = size / 8;
    const auto width = size * 1.16, depth = size * 0.91;
    const auto setback = rise * 0.43;
    for (int tier = 0; tier < tiers; ++tier) {
        const auto top = base + (tier + 1) * rise;
        const auto ledge = depth / 2 - tier * setback;
        mesh.box(x, top, z, width - tier * rise * 1.22, rise, 2 * ledge,
                 Limestone, Tile::Stone, Tile::Stone, 2.7);
        mesh.box(x, top, z, width - tier * rise * 1.22 + 0.18, 0.21, 2 * ledge + 0.18,
                 Ochre, Tile::Carving, Tile::Stone);
    }
    const auto approach = size * 0.16;
    const auto stairFront = z - depth / 2 - approach;
    const auto tread = (approach + (tiers - 1) * setback) / steps;
    for (int step = 0; step < steps; ++step) {
        const auto height = (step + 1) * rise / 4;
        mesh.box(x, base + height, stairFront + (step + 0.5) * tread, size * 0.26,
                 height, tread, Limestone, Tile::Stone);
    }
    const auto landing = base + tiers * rise;
    mesh.box(x, landing + 0.24, z, size * 0.45, 0.24, size * 0.34, Jade, Tile::Carving, Tile::Stone);
    for (const int side : {-1, 1}) {
        mesh.box(x + side * size * 0.15, landing + 1.95, z, size * 0.115, 1.95, size * 0.28,
                 Limestone, Tile::Stone);
    }
    mesh.box(x, landing + 2.45, z, size * 0.45, 0.56, size * 0.32, Ochre, Tile::Carving, Tile::Stone);
    mesh.box(x, landing + 1.95, z + size * 0.1, size * 0.21, 1.95, size * 0.07, Ochre, Tile::Stone);
    mesh.box(x, landing + 2.78, z, size * 0.39, 0.33, size * 0.28, Limestone, Tile::Stone);
}

void buildRockRidge(MeshBuilder& mesh, double x, double z, double top) {
    constexpr Tint Rock{0.33, 0.42, 0.29};
    const Point a{x - 3.5, top - 2, z - 1.7}, b{x + 2.8, top, z - 0.9};
    const Point c{x + 3.5, top - 1.3, z + 3}, d{x - 2.5, top - 1.7, z + 4};
    const Point e{x - 9, -18, z - 6}, f{x + 9, -18, z - 5};
    const Point g{x + 7, -18, z + 8}, h{x - 8, -18, z + 7};
    mesh.face({a, b, c, d}, Rock, Tile::Concrete, 2, 2, 1.1f);
    mesh.face({e, f, b, a}, Rock, Tile::Concrete, 4, 7, 0.84f);
    mesh.face({h, g, c, d}, Rock, Tile::Concrete, 4, 7, 0.72f);
    mesh.face({e, h, d, a}, Rock, Tile::Concrete, 4, 7, 0.76f);
    mesh.face({f, g, c, b}, Rock, Tile::Concrete, 4, 7, 0.93f);
}

void buildAztecScenery(MeshBuilder& mesh, const Segment& segment, Random& random) {
    const auto [x, z] = segment.relativePoint(0, segment.length * 0.53);
    for (const int side : {-1, 1}) {
        if ((side == 1) == (segment.id % 2 == 0)) {
            const auto offset = 18 + random.next() * 7;
            const auto size = 9 + random.next() * 5;
            const auto templeX = x + side * roadsideOffset(offset, 2, size * 0.58 + 0.1, size * 0.615);
            buildTemple(mesh, templeX, z + 2, -4.8, size);
        }
        const auto treeX = x + side * roadsideOffset(11 + random.next() * 4, 0, 2.9, 2.3);
        const auto treeZ = z;
        const auto top = 2 + random.next() * 4.4;
        mesh.box(treeX, top, treeZ, 0.52, top + 9, 0.55, {0.47, 0.35, 0.23}, Tile::Concrete);
        mesh.box(treeX, top + 1.95, treeZ, 4.15, 2.25, 3.7, {0.37, 0.55, 0.28}, Tile::Concrete);
        mesh.box(treeX + side * 1.2, top + 1.03, treeZ + 0.65, 3.35, 1.55, 3.2, {0.26, 0.47, 0.29}, Tile::Concrete);
        mesh.box(treeX - side * 0.6, top + 2.69, treeZ - 0.77, 2.6, 1.18, 2.25, {0.52, 0.60, 0.35}, Tile::Concrete);
        const auto ridgeTop = 7 + random.next() * 14;
        buildRockRidge(mesh, x + side * roadsideOffset(35 + random.next() * 19, 10, 9, 8), z + 10, ridgeTop);
    }
}

void buildNeonScenery(MeshBuilder& mesh, const Segment& segment, Random& random) {
    const auto [x, z] = segment.relativePoint(0, segment.length * 0.5);
    constexpr Tint Roof{0.22, 0.23, 0.35};
    constexpr Tint Cyan{0.28, 0.95, 1.0};
    for (const int side : {-1, 1}) {
        const auto offset = 17 + random.next() * 8;
        const auto zOffset = (random.next() - 0.5) * 6;
        const auto top = 12 + random.next() * 12;
        const auto width = 6 + random.next() * 4;
        const auto depth = 5 + random.next() * 5;
        const auto towerX = x + side * roadsideOffset(offset, zOffset, width / 2 + 0.15, depth / 2 + 0.28);
        const auto towerZ = z + zOffset;
        const auto light = side == 1 ? Cyan : Fuchsia;
        const auto glass = side == 1 ? Tint{0.44, 0.70, 0.90} : Tint{0.85, 0.47, 0.71};
        mesh.box(towerX, top, towerZ, width, top + 19, depth, glass, Tile::Tower, Tile::Steel, 4.2);
        mesh.box(towerX, top + 0.6, towerZ, width + 0.3, 0.75, depth + 0.3, Roof, Tile::Steel);
        mesh.box(towerX, top + 3.7, towerZ + 0.6, width * 0.60, 3.18, depth * 0.68,
                 glass, Tile::Tower, Tile::Steel, 4.2);
        mesh.box(towerX, top + 3.75, towerZ + 0.6, width * 0.62, 0.13, depth * 0.70, light, Tile::Solid);
        mesh.box(towerX, top + 6.1, towerZ + 0.6, 0.17, 2.42, 0.17, light, Tile::Light);

        const auto facadeX = towerX - side * width / 2;
        const auto facadeZ = towerZ - depth / 2;
        mesh.box(facadeX, top, facadeZ, 0.16, top + 7.0, 0.18, light, Tile::Solid);
        mesh.box(towerX, top - 2.8, facadeZ, width + 0.1, 0.16, 0.16, light, Tile::Solid);
        mesh.box(towerX, 5.5, facadeZ - 0.14, width * 0.82, 1.92, 0.28, light, Tile::Sign, Tile::Steel, 6);
        mesh.box(facadeX, 3.55, towerZ, 0.28, 1.70, depth * 0.8, light, Tile::Sign, Tile::Steel, 6);

        const auto farX = x + side * (33 + random.next() * 13);
        const auto farTop = 16 + random.next() * 24;
        mesh.box(farX, farTop, z + 10, 7.5, farTop + 23, 8.2, {0.44, 0.37, 0.59},
                 Tile::Tower, Tile::Steel, 4.6);
        mesh.box(farX, farTop + 0.3, z + 10, 7.5, 0.32, 8.2, {0.55, 0.39, 0.73}, Tile::Light);
    }
}

Mesh buildSegment(const Segment& segment, std::uint32_t seed, Theme theme) {
    MeshBuilder mesh(segment);
    if (segment.launchPad) {
        buildLaunchPad(mesh, segment, Tracks[static_cast<int>(theme)]);
        return mesh.upload();
    }
    Random random(seed ^ ((static_cast<std::uint32_t>(segment.id) + 1) * 89531u));
    buildTrack(mesh, segment, theme);
    mesh.beginScenery();
    if (theme != Theme::Acid) mesh.useWorldAxes();
    switch (theme) {
        case Theme::Acid: buildAcidScenery(mesh, segment, random); break;
        case Theme::Panelka: buildPanelkaScenery(mesh, segment, random); break;
        case Theme::Aztec: buildAztecScenery(mesh, segment, random); break;
        case Theme::Neon: buildNeonScenery(mesh, segment, random); break;
    }
    return mesh.upload();
}

} // namespace

Renderer::Renderer()
    : world_(LoadMaterialDefault()), atlas_(makeAtlas()),
      sky_(LoadShaderFromMemory(nullptr, SkyFragment)), film_(LoadShaderFromMemory(nullptr, FilmFragment)) {
    world_.shader = LoadShaderFromMemory(WorldVertex, WorldFragment);
    world_.maps[MATERIAL_MAP_DIFFUSE].texture = atlas_;
    fogColors_ = GetShaderLocation(world_.shader, "fogColors[0]");
    fogDensity_ = GetShaderLocation(world_.shader, "fogDensity");
    dissolve_ = GetShaderLocation(world_.shader, "dissolve");
    skyColors_ = GetShaderLocation(sky_, "skyColors[0]");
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

void Renderer::updateChunks(const Course& course, Theme theme) {
    if (course_ != &course || theme_ != theme) {
        clearCourse();
        course_ = &course;
        theme_ = theme;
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
            chunks_.emplace(segment.id, buildSegment(segment, course.seed(), theme));
        }
    }
}

void Renderer::drawScene(const Course& course, View view, float verticalFov, int width, int height,
                         int pixelWidth, int pixelHeight, const std::optional<AtmosphereBlend>& blend,
                         float dissolve) {
    ClearBackground(Color{30, 39, 27, 255});
    const auto atmosphere = blendAtmospheres(theme_, blend);
    const Vector2 resolution{static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)};
    const Vector2 skyView{static_cast<float>(-std::tan(view.pitch) / std::tan(verticalFov * Pi / 360)),
                         static_cast<float>(view.yaw + view.skyYawOffset)};
    const auto drawSky = [&](Color color) {
        BeginShaderMode(sky_);
        SetShaderValue(sky_, skyResolution_, &resolution, SHADER_UNIFORM_VEC2);
        SetShaderValue(sky_, skyView_, &skyView, SHADER_UNIFORM_VEC2);
        SetShaderValueV(sky_, skyColors_, atmosphere.sky, SHADER_UNIFORM_VEC3, 4);
        DrawRectangle(0, 0, width, height, color);
        EndShaderMode();
    };
    drawSky(WHITE);

    const auto cosPitch = std::cos(view.pitch);
    const Camera3D camera{
        {0, 0, 0},
        {static_cast<float>(-std::sin(view.yaw) * cosPitch), static_cast<float>(std::sin(view.pitch)),
         static_cast<float>(std::cos(view.yaw) * cosPitch)},
        {0, 1, 0}, verticalFov, CAMERA_PERSPECTIVE
    };

    BeginMode3D(camera);
    rlDisableBackfaceCulling();
    SetShaderValueV(world_.shader, fogColors_, atmosphere.fog, SHADER_UNIFORM_VEC3, 2);
    SetShaderValue(world_.shader, fogDensity_, &atmosphere.density, SHADER_UNIFORM_FLOAT);
    SetShaderValue(world_.shader, dissolve_, &dissolve, SHADER_UNIFORM_FLOAT);
    for (const auto& segment : course.segments()) {
        const auto transform = MatrixTranslate(static_cast<float>(view.x - segment.x),
                                               static_cast<float>(-view.y),
                                               static_cast<float>(segment.z - view.z));
        DrawMesh(chunks_.at(segment.id), world_, transform);
    }
    rlEnableBackfaceCulling();
    EndMode3D();
    if (blend && blend->haze > 0) drawSky(Fade(WHITE, blend->haze));
}

void Renderer::draw(const Course& course, View view, int horizontalFov, bool lowRes, Theme theme,
                    std::optional<AtmosphereBlend> blend, float dissolve) {
    const int width = GetScreenWidth(), height = GetScreenHeight();
    const int pixelWidth = GetRenderWidth(), pixelHeight = GetRenderHeight();
    if (width <= 0 || height <= 0 || pixelWidth <= 0 || pixelHeight <= 0) return;

    updateChunks(course, theme);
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
        drawScene(course, view, verticalFov, targetWidth, targetHeight, targetWidth, targetHeight, blend, dissolve);
        EndTextureMode();
        DrawTexturePro(lowRes_.texture, {0, 0, static_cast<float>(targetWidth), -static_cast<float>(targetHeight)},
                       {0, 0, static_cast<float>(width), static_cast<float>(height)}, {0, 0}, 0, WHITE);
    } else {
        drawScene(course, view, verticalFov, width, height, pixelWidth, pixelHeight, blend, dissolve);
    }

    const Vector2 resolution{static_cast<float>(pixelWidth), static_cast<float>(pixelHeight)};
    BeginShaderMode(film_);
    SetShaderValue(film_, filmResolution_, &resolution, SHADER_UNIFORM_VEC2);
    DrawRectangle(0, 0, width, height, WHITE);
    EndShaderMode();
}

} // namespace voidstep
