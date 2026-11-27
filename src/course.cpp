#include "course.hpp"

#include <algorithm>
#include <cmath>

namespace voidstep {
namespace {

constexpr double CourseAhead = 142;
constexpr double CourseBehind = 42;
constexpr double PlayerRadius = 0.29;
constexpr double GroundAccel = 10;
constexpr double AirAccel = 10;
constexpr double AirWishCap = 30 / UnitsPerMeter;
constexpr double GroundFriction = 4;
constexpr double StopSpeed = 100 / UnitsPerMeter;
constexpr double JumpSpeed = 9.25;
constexpr double Gravity = 21;
constexpr double MinPlatformY = -1.5;
constexpr double DeckMargin = 0.04;
constexpr double MaxHeading = 55 * Pi / 180;

bool hitsObstacle(const Contact& contact, double feet) {
    if (!contact.segment) return false;

    const auto& segment = *contact.segment;
    for (int i = 0; i < segment.obstacleCount; ++i) {
        const auto& obstacle = segment.obstacles[i];
        if (std::abs(contact.point.lateral - obstacle.lateral) < obstacle.width / 2 + PlayerRadius
            && std::abs(contact.point.along - obstacle.along) < obstacle.depth / 2 + PlayerRadius
            && feet < segment.y + obstacle.height && feet + EyeHeight > segment.y) {
            return true;
        }
    }
    return false;
}

} // namespace

double Random::next() {
    state_ += 0x6d2b79f5u;
    auto value = (state_ ^ (state_ >> 15)) * (state_ | 1u);
    value ^= value + (value ^ (value >> 7)) * (value | 61u);
    return (value ^ (value >> 14)) / 4294967296.0;
}

Segment::Segment(int id, double x, double z, double yaw, double y, double start,
                 double width, double length, double gap, double turn)
    : id(id), x(x), z(z), yaw(yaw), y(y), start(start), width(width), length(length),
      gap(gap), turn(turn), end(start + length), sinYaw_(std::sin(yaw)),
      cosYaw_(std::cos(yaw)), radius_(turn == 0 ? 0 : length / turn) {}

TrackPoint Segment::relativePoint(double lateral, double along) const {
    if (radius_ != 0) {
        const auto angle = along / radius_;
        const auto offset = radius_ - lateral;
        lateral = radius_ - offset * std::cos(angle);
        along = offset * std::sin(angle);
    }
    return {lateral * cosYaw_ + along * sinYaw_, along * cosYaw_ - lateral * sinYaw_};
}

TrackPoint Segment::localPoint(double worldX, double worldZ) const {
    const auto dx = worldX - x;
    const auto dz = worldZ - z;
    const auto lateral = dx * cosYaw_ - dz * sinYaw_;
    const auto along = dx * sinYaw_ + dz * cosYaw_;
    if (radius_ == 0) return {lateral, along};

    const auto radial = radius_ - lateral;
    return {
        radius_ - std::copysign(std::hypot(radial, along), radius_),
        radius_ * std::atan2(along / radius_, radial / radius_)
    };
}

Course::Course(std::uint32_t seed, MapOptions options)
    : seed_(seed), options_(options), random_(seed) {
    segments_.emplace_back(0, 0, -7, 0, 0, -7, 9, 24);
    advance(0);
}

void Course::advance(double position) {
    while (segments_.back().end < position + CourseAhead) addSegment();
    while (segments_.front().end < position - CourseBehind) segments_.pop_front();
}

void Course::addSegment() {
    const auto& previous = segments_.back();
    const int id = previous.id + 1;
    const auto difficulty = std::min(1.0, id / 29.0);
    const auto yaw = previous.yaw + previous.turn;
    double turn = 0;
    if (options_.bends && straightsUntilTurn_ == 0) {
        const auto angle = (id == 2 ? 46 : 34 + random_.next() * (18 + 12 * difficulty)) * Pi / 180;
        turn = (id == 2 || random_.next() < 0.5) ? angle : -angle;
        if (std::abs(yaw + turn) > MaxHeading) turn = -turn;
        turn = std::clamp(yaw + turn, -MaxHeading, MaxHeading) - yaw;
        straightsUntilTurn_ = 1 + static_cast<int>(random_.next() * 3);
    } else if (options_.bends) {
        --straightsUntilTurn_;
    }

    // The platforms on either side of a bend meet flush at their entry and exit.
    const bool joined = turn != 0 || previous.turn != 0;
    const auto width = joined ? previous.width : 8.3 - difficulty * 1.5 + random_.next() * 0.9;
    double gap = 0;
    if (!joined && options_.gaps) {
        gap = id == 1 ? 2.8 : 2.25 + random_.next() * (2 + difficulty * 1.1);
    }
    const auto [endX, endZ] = previous.relativePoint(0, previous.length);
    const auto x = previous.x + endX + std::sin(yaw) * gap;
    const auto z = previous.z + endZ + std::cos(yaw) * gap;
    const auto length = turn != 0 ? 17.5 + random_.next() * 5.5 : 12.5 + random_.next() * 8.5;
    const auto y = gap == 0 ? previous.y
        : std::clamp(previous.y + (random_.next() - 0.5) * (0.65 + difficulty * 1.05),
                     MinPlatformY, 1.7);
    auto& segment = segments_.emplace_back(id, x, z, yaw, y, previous.end + gap,
                                          width, length, gap, turn);

    // Leave bends open so the player can choose a line through them.
    if (!options_.obstacles || turn != 0) return;
    if (id == 1) {
        segment.obstacles[segment.obstacleCount++] = {-width * 0.29, 6.7, 2.15, 1.5, 1.45};
    } else if (id % 6 == 0) {
        segment.obstacles[segment.obstacleCount++] = {0, length * 0.43, width - 0.16, 0.74, 0.58};
    } else {
        const auto side = random_.next() < 0.5 ? -1 : 1;
        segment.obstacles[segment.obstacleCount++] = {
            side * width * 0.24, 4.8 + random_.next() * 2.5, width * 0.39, 1.25 + random_.next(), 1.3
        };
        if (id > 3 && random_.next() < 0.22 + difficulty * 0.37) {
            segment.obstacles[segment.obstacleCount++] = {
                -side * width * 0.25, length - 3.1, width * 0.36, 1.2 + random_.next(), 1.5
            };
        }
    }
}

Contact Course::locate(double x, double z) const {
    Contact approach;
    for (const auto& segment : segments_) {
        const auto point = segment.localPoint(x, z);
        const auto lateral = std::abs(point.lateral);
        if (point.along < -segment.gap - DeckMargin || point.along > segment.length + DeckMargin
            || lateral > segment.width / 2 + PlayerRadius) continue;

        const bool overTrack = lateral <= segment.width / 2 + DeckMargin;
        const bool onDeck = overTrack && point.along >= -DeckMargin;
        const Contact contact{&segment, point, onDeck, overTrack};
        if (onDeck) return contact;
        if (!approach.segment) approach = contact;
    }
    return approach;
}

double Runner::speed() const {
    return std::hypot(vx_, vz_);
}

View Runner::camera(double kick) const {
    return {x_, y_ + EyeHeight - kick, z_, yaw_, pitch_};
}

void Runner::look(double horizontal, double vertical) {
    yaw_ = std::fmod(yaw_ + horizontal, 2 * Pi);
    pitch_ = std::clamp(pitch_ - vertical, -1.34, 1.34);
}

RunEvent Runner::step(Course& course, double dt, double forward, double strafe, bool heldJump) {
    const bool wasGrounded = grounded_;
    const bool canJump = wasGrounded || coyote_ > 0;
    const bool jumping = canJump && (heldJump || jumpBuffer_ > 0);
    const bool groundMove = wasGrounded && !jumping;
    coyote_ = wasGrounded ? CoyoteTime : coyote_ - dt;
    jumpBuffer_ = std::max(0.0, jumpBuffer_ - dt);

    if (groundMove) {
        still_ += dt;
        if (still_ > 0.17) chain_ = 0;
        const auto currentSpeed = speed();
        if (currentSpeed > 0) {
            const auto drop = std::max(currentSpeed, StopSpeed) * GroundFriction * dt;
            const auto friction = std::max(0.0, currentSpeed - drop) / currentSpeed;
            vx_ *= friction;
            vz_ *= friction;
        }
    }

    if (jumping) {
        const bool linking = chain_ > 0 && still_ <= 0.17;
        chain_ = linking ? chain_ + 1 : 1;
        longestChain_ = std::max(longestChain_, chain_);
        vy_ = JumpSpeed;
        coyote_ = 0;
        jumpBuffer_ = 0;
    }

    const auto inputLength = std::hypot(forward, strafe);
    if (inputLength > 0) {
        const auto sinYaw = std::sin(yaw_);
        const auto cosYaw = std::cos(yaw_);
        const auto wishX = (sinYaw * forward + cosYaw * strafe) / inputLength;
        const auto wishZ = (cosYaw * forward - sinYaw * strafe) / inputLength;
        const auto wishSpeed = StartSpeed * std::min(inputLength, 1.0);
        const auto projection = vx_ * wishX + vz_ * wishZ;
        // GoldSrc caps the projection in air and uses full wish speed for acceleration.
        const auto target = groundMove ? wishSpeed : std::min(wishSpeed, AirWishCap);
        const auto accel = (groundMove ? GroundAccel : AirAccel) * wishSpeed * dt;
        const auto amount = std::clamp(target - projection, 0.0, accel);
        vx_ += wishX * amount;
        vz_ += wishZ * amount;
    }

    x_ += vx_ * dt;
    z_ += vz_ * dt;
    const auto contact = course.locate(x_, z_);
    const auto* surface = contact.onDeck ? contact.segment : nullptr;
    const auto previousY = y_;
    grounded_ = false;

    if (wasGrounded && !jumping && surface && std::abs(surface->y - y_) < 0.06) {
        y_ = surface->y;
        vy_ = 0;
        grounded_ = true;
    } else {
        vy_ -= Gravity * dt;
        y_ += vy_ * dt;
        if (surface && vy_ <= 0 && previousY >= surface->y - 0.025 && y_ <= surface->y) {
            y_ = surface->y;
            vy_ = 0;
            still_ = 0;
            grounded_ = true;
        }
    }

    const bool obstacleHit = hitsObstacle(contact, y_);
    if (contact.overTrack && y_ >= MinPlatformY) {
        bestDistance_ = std::max(bestDistance_,
                                 std::min(contact.segment->end, contact.segment->start + contact.point.along));
        course.advance(bestDistance_);
    }
    if (obstacleHit) return RunEvent::Obstacle;
    if (y_ < -9) return RunEvent::Fall;
    if (jumping) return RunEvent::Jump;
    if (grounded_ && !wasGrounded) return RunEvent::Land;
    return RunEvent::None;
}

View previewCamera(const Course& course, double time) {
    const auto position = 4 + 49 * (1 - std::cos(time * 0.29)) / 2;
    const auto& segments = course.segments();
    const auto segment = std::find_if(segments.begin(), segments.end(), [position](const Segment& part) {
        return part.end >= position;
    });
    const auto along = position - segment->start;
    const auto yaw = segment->yaw + segment->turn * std::clamp(along / segment->length, 0.0, 1.0);
    const auto [x, z] = segment->relativePoint(-2.5 + std::sin(time * 0.29) * 0.8, along);
    return {segment->x + x, 5.2 + std::sin(time * 0.58) * 0.4, segment->z + z, yaw + 0.08, -0.21};
}

} // namespace voidstep
