#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <numbers>
#include <optional>

namespace voidstep {

inline constexpr double Pi = std::numbers::pi;
inline constexpr double MaxCourseHeading = 55 * Pi / 180;
inline constexpr double StartSpeed = 8.4;
inline constexpr double UnitsPerMeter = 320.0 / StartSpeed;
inline constexpr double EyeHeight = 1.65;
inline constexpr double FixedStep = 1.0 / 120.0;
inline constexpr std::uint32_t PreviewSeed = 194951;
inline constexpr int TourPartLength = 500;
inline constexpr int TourStageLength = 3 * TourPartLength;
inline constexpr double RespawnDistance = 400;

enum class CourseLayout { Endless, TourStage };

struct MapOptions {
    bool obstacles = true;
    bool bends = true;
    bool gaps = true;

    int recordIndex() const { return !obstacles + 2 * !bends + 4 * !gaps; }
};

class Random {
public:
    explicit Random(std::uint32_t seed) : state_(seed) {}
    double next();

private:
    std::uint32_t state_;
};

struct TrackPoint {
    double lateral;
    double along;
};

struct Obstacle {
    double lateral;
    double along;
    double width;
    double height;
    double depth;
};

struct Segment {
    Segment(int id, double x, double z, double yaw, double y, double start,
            double width, double length, double gap = 0, double turn = 0);

    TrackPoint relativePoint(double lateral, double along) const;
    TrackPoint localPoint(double worldX, double worldZ) const;

    int id;
    double x, z, yaw, y, start, width, length, gap, turn, end;
    std::array<Obstacle, 2> obstacles{};
    int obstacleCount = 0;
    bool launchPad = false;

private:
    double sinYaw_, cosYaw_, radius_;
};

struct Contact {
    const Segment* segment = nullptr;
    TrackPoint point{};
    bool onDeck = false;
    bool overTrack = false;
};

class Course {
public:
    explicit Course(std::uint32_t seed, MapOptions options = {});
    Course(std::uint32_t seed, CourseLayout layout);
    void advance(double position);
    const Segment& respawnDeck(double position);
    const Segment& segmentAt(double position) const;
    Contact locate(double x, double z) const;
    std::uint32_t seed() const { return seed_; }
    const std::deque<Segment>& segments() const { return segments_; }

private:
    Course(std::uint32_t seed, MapOptions options, CourseLayout layout);
    void addSegment();

    std::uint32_t seed_;
    MapOptions options_;
    CourseLayout layout_;
    Random random_;
    int straightsUntilTurn_ = 1;
    std::deque<Segment> segments_;
};

enum class RunEvent { None, Jump, Land, Obstacle, Fall, LaunchPad, NextStage, Respawn };

struct View {
    double x, y, z, yaw, pitch;
    double skyYawOffset = 0;
};

class Runner {
public:
    double speed() const;
    View camera(double kick) const;
    void look(double horizontal, double vertical);
    void bufferJump() { if (!respawn_) jumpBuffer_ = 0.14; }
    void clearJump() { jumpBuffer_ = 0; }
    void launch();
    std::optional<double> flightProgress() const;
    void beginRespawn(bool obstacleHit);
    void respawnAt(Course& course, double position);
    std::optional<double> respawnProgress() const;
    float courseDissolve() const;
    RunEvent step(Course& course, double dt, double forward, double strafe, bool heldJump);

    int chain() const { return chain_; }
    int longestChain() const { return longestChain_; }
    double bestDistance() const { return bestDistance_; }
    double position() const { return position_; }

private:
    struct Flight {
        double initialHeight;
        double elapsed = 0;
    };

    struct Respawn {
        enum class Phase { Dissolve, Drop, Descend };

        Phase phase;
        bool obstacleHit;
        double elapsed = 0;
        double landingHeight = 0;
        double landingPosition = 0;
    };

    RunEvent fly(double dt);
    RunEvent stepRespawn(const Course& course, double dt);
    double moveRespawnAlong(const Course& course, double position);

    double x_ = 0, y_ = 0, z_ = 0;
    double vx_ = 0, vy_ = 0, vz_ = 0;
    double yaw_ = 0, pitch_ = -0.065;
    double skyYawOffset_ = 0;
    bool grounded_ = true;
    static constexpr double CoyoteTime = 0.09;
    double coyote_ = CoyoteTime;
    double still_ = 1;
    int chain_ = 0;
    int longestChain_ = 0;
    double bestDistance_ = 0;
    double position_ = 0;
    double jumpBuffer_ = 0;
    std::optional<Flight> flight_;
    std::optional<Respawn> respawn_;
};

View previewCamera(const Course& course, double time);

} // namespace voidstep
