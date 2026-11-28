#include "course.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace voidstep {
namespace {

constexpr double CourseAhead = 142;
constexpr double PlayerRadius = 0.29;
constexpr double GroundAccel = 10;
constexpr double AirAccel = 10;
constexpr double AirWishCap = 30 / UnitsPerMeter;
constexpr double GroundFriction = 4;
constexpr double StopSpeed = 100 / UnitsPerMeter;
constexpr double JumpSpeed = 9.25;
constexpr double Gravity = 21;
constexpr double FlightDuration = 4.2;
constexpr double FlightHeight = 52;
constexpr double RespawnSpeed = 900 / UnitsPerMeter;
constexpr double RespawnDescentTime = FlightDuration / 2;
constexpr double RespawnApproach = RespawnSpeed * RespawnDescentTime;
constexpr double RespawnRunout = RespawnSpeed / GroundFriction;
constexpr double CourseBehind = 42 + RespawnDistance + RespawnApproach;
constexpr double RespawnDropBottom = -20;
constexpr double RespawnHazeStart = -9;
constexpr double DissolveInterval = 0.1;
constexpr int DissolveTicks = 10;
constexpr double MinPlatformY = -1.5;
constexpr double DeckMargin = 0.04;
constexpr double FallThreshold = MinPlatformY - DeckMargin;

const Obstacle* hitObstacle(const Contact& contact, double feet) {
    if (!contact.segment) return nullptr;

    const auto& segment = *contact.segment;
    for (int i = 0; i < segment.obstacleCount; ++i) {
        const auto& obstacle = segment.obstacles[i];
        if (std::abs(contact.point.lateral - obstacle.lateral) < obstacle.width / 2 + PlayerRadius
            && std::abs(contact.point.along - obstacle.along) < obstacle.depth / 2 + PlayerRadius
            && feet < segment.y + obstacle.height && feet + EyeHeight > segment.y) {
            return &obstacle;
        }
    }
    return nullptr;
}

double flightHeight(double initialHeight, double progress) {
    return (initialHeight + 4 * FlightHeight * progress) * (1 - progress);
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
    : Course(seed, options, CourseLayout::Endless) {}

Course::Course(std::uint32_t seed, CourseLayout layout)
    : Course(seed, {}, layout) {}

Course::Course(std::uint32_t seed, MapOptions options, CourseLayout layout)
    : seed_(seed), options_(options), layout_(layout), random_(seed) {
    segments_.emplace_back(0, 0, -7, 0, 0, -7, 9, 24);
    advance(0);
}

void Course::advance(double position) {
    while (!segments_.back().launchPad && segments_.back().end < position + CourseAhead) addSegment();
    while (segments_.size() > 1 && segments_.front().end < position - CourseBehind) segments_.pop_front();
}

const Segment& Course::respawnDeck(double position) {
    if (segments_.front().id != 0 && position - RespawnApproach - 2 * RespawnRunout < segments_.front().start) {
        *this = Course(seed_, options_, layout_);
    }
    advance(position);
    return segmentAt(position);
}

const Segment& Course::segmentAt(double position) const {
    const auto next = std::upper_bound(segments_.begin(), segments_.end(), position, [](double at, const Segment& segment) {
        return at < segment.start;
    });
    return next == segments_.begin() ? segments_.front() : *std::prev(next);
}

void Course::addSegment() {
    const auto& previous = segments_.back();
    const int id = previous.id + 1;
    const auto difficulty = std::min(1.0, id / 29.0);
    const auto yaw = previous.yaw + previous.turn;
    const auto [endX, endZ] = previous.relativePoint(0, previous.length);
    const bool tour = layout_ == CourseLayout::TourStage;
    if (tour && previous.end == TourStageLength) {
        auto& pad = segments_.emplace_back(id, previous.x + endX, previous.z + endZ, yaw, previous.y,
                                           TourStageLength, 16, 18);
        pad.launchPad = true;
        return;
    }
    const bool obstacles = tour ? previous.end >= TourPartLength : options_.obstacles;
    const bool gaps = tour ? previous.end >= 2 * TourPartLength : options_.gaps;
    double turn = 0;
    if (options_.bends && straightsUntilTurn_ == 0) {
        const auto angle = (id == 2 ? 46 : 34 + random_.next() * (18 + 12 * difficulty)) * Pi / 180;
        turn = (id == 2 || random_.next() < 0.5) ? angle : -angle;
        if (std::abs(yaw + turn) > MaxCourseHeading) turn = -turn;
        turn = std::clamp(yaw + turn, -MaxCourseHeading, MaxCourseHeading) - yaw;
        straightsUntilTurn_ = 1 + static_cast<int>(random_.next() * 3);
    } else if (options_.bends) {
        --straightsUntilTurn_;
    }

    // The platforms on either side of a bend meet flush at their entry and exit.
    const bool joined = turn != 0 || previous.turn != 0;
    const auto width = joined ? previous.width : 8.3 - difficulty * 1.5 + random_.next() * 0.9;
    double gap = 0;
    if (!joined && gaps) {
        gap = id == 1 ? 2.8 : 2.25 + random_.next() * (2 + difficulty * 1.1);
    }
    const auto x = previous.x + endX + std::sin(yaw) * gap;
    const auto z = previous.z + endZ + std::cos(yaw) * gap;
    auto length = turn != 0 ? 17.5 + random_.next() * 5.5 : 12.5 + random_.next() * 8.5;
    const auto start = previous.end + gap;
    const auto boundary = gaps ? TourStageLength : obstacles ? 2 * TourPartLength : TourPartLength;
    // Extend the last segment of a part when a gap and another full deck would leave too little room.
    const bool endsPart = tour && length + 18 >= boundary - start;
    if (endsPart) length = boundary - start;
    const auto y = gap == 0 ? previous.y
        : std::clamp(previous.y + (random_.next() - 0.5) * (0.65 + difficulty * 1.05),
                     MinPlatformY, 1.7);
    auto& segment = segments_.emplace_back(id, x, z, yaw, y, start, width, length, gap, turn);
    if (endsPart) segment.end = boundary;

    // Leave bends open so the player can choose a line through them.
    if (!obstacles || turn != 0) return;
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
    const auto progress = respawn_ && respawn_->phase == Respawn::Phase::Descend
        ? respawnProgress() : flightProgress();
    const auto flightTilt = progress ? 0.40 * std::sin(2 * Pi * *progress) : 0;
    return {x_, y_ + EyeHeight - kick, z_, yaw_, std::clamp(pitch_ + flightTilt, -1.34, 1.34), skyYawOffset_};
}

void Runner::look(double horizontal, double vertical) {
    yaw_ = std::fmod(yaw_ + horizontal, 2 * Pi);
    pitch_ = std::clamp(pitch_ - vertical, -1.34, 1.34);
}

void Runner::launch() {
    flight_.emplace(y_);
    grounded_ = false;
    coyote_ = 0;
    clearJump();
}

std::optional<double> Runner::flightProgress() const {
    if (!flight_) return std::nullopt;
    return flight_->elapsed / FlightDuration;
}

void Runner::beginRespawn(bool obstacleHit) {
    using Phase = Respawn::Phase;
    respawn_.emplace(Respawn{obstacleHit ? Phase::Dissolve : Phase::Drop, obstacleHit});
    vx_ = vz_ = 0;
    if (obstacleHit) vy_ = 0;
    grounded_ = false;
    coyote_ = 0;
    chain_ = 0;
    clearJump();
}

void Runner::respawnAt(Course& course, double position) {
    const auto& deck = course.respawnDeck(position);
    constexpr double clearance = PlayerRadius + DeckMargin;
    const auto endClearance = position >= deck.end ? clearance + RespawnRunout : clearance;
    auto along = std::clamp(position - deck.start, clearance, deck.length - endClearance);
    // Leave room to slow down or jump when the target is inside a barrier or past a deck in a gap.
    for (int i = deck.obstacleCount - 1; i >= 0; --i) {
        const auto& obstacle = deck.obstacles[i];
        const auto depth = obstacle.depth / 2 + clearance;
        if (std::abs(obstacle.lateral) < obstacle.width / 2 + clearance
            && std::abs(along - obstacle.along) < depth) {
            along = std::max(clearance, obstacle.along - depth - RespawnRunout);
        }
    }

    y_ = deck.y + flightHeight(0, 0.5);
    respawn_->phase = Respawn::Phase::Descend;
    respawn_->elapsed = 0;
    respawn_->landingHeight = deck.y;
    respawn_->landingPosition = deck.start + along;
    const auto heading = moveRespawnAlong(course, respawn_->landingPosition - RespawnApproach);
    skyYawOffset_ += yaw_ - heading;
    yaw_ = heading;
}

double Runner::moveRespawnAlong(const Course& course, double position) {
    const auto& deck = course.segmentAt(position);
    const auto along = position - deck.start;
    const auto [x, z] = deck.relativePoint(0, along);
    x_ = deck.x + x;
    z_ = deck.z + z;
    const auto heading = deck.yaw + deck.turn * along / deck.length;
    vx_ = RespawnSpeed * std::sin(heading);
    vz_ = RespawnSpeed * std::cos(heading);
    position_ = position;
    bestDistance_ = std::max(0.0, position);
    return heading;
}

std::optional<double> Runner::respawnProgress() const {
    using Phase = Respawn::Phase;
    if (!respawn_ || respawn_->phase == Phase::Dissolve) return std::nullopt;
    if (respawn_->phase == Phase::Descend) return 0.5 + respawn_->elapsed / FlightDuration;
    const auto depth = std::clamp((y_ - RespawnHazeStart) / (RespawnDropBottom - RespawnHazeStart), 0.0, 1.0);
    return 0.26 + 0.24 * depth;
}

float Runner::courseDissolve() const {
    using Phase = Respawn::Phase;
    if (!respawn_ || !respawn_->obstacleHit || respawn_->phase == Phase::Descend) return 0;
    if (respawn_->phase == Phase::Drop) return 1;
    return static_cast<float>(std::floor((respawn_->elapsed + 1e-9) / DissolveInterval) / DissolveTicks);
}

RunEvent Runner::stepRespawn(const Course& course, double dt) {
    using Phase = Respawn::Phase;
    auto& respawn = *respawn_;
    respawn.elapsed += dt;
    if (respawn.phase == Phase::Dissolve) {
        if (respawn.elapsed + 1e-9 >= DissolveInterval * DissolveTicks) respawn.phase = Phase::Drop;
        return RunEvent::None;
    }
    if (respawn.phase == Phase::Drop) {
        vy_ -= Gravity * dt;
        y_ += vy_ * dt;
        return y_ <= RespawnDropBottom ? RunEvent::Respawn : RunEvent::None;
    }

    const auto remaining = std::max(0.0, RespawnDescentTime - respawn.elapsed);
    const auto previousHeading = std::atan2(vx_, vz_);
    const auto heading = moveRespawnAlong(course, respawn.landingPosition - RespawnSpeed * remaining);
    yaw_ += heading - previousHeading;
    const auto progress = 1 - remaining / FlightDuration;
    y_ = respawn.landingHeight + flightHeight(0, progress);
    if (remaining > 0) return RunEvent::None;
    respawn_.reset();
    grounded_ = true;
    coyote_ = CoyoteTime;
    still_ = vy_ = 0;
    return RunEvent::Land;
}

RunEvent Runner::fly(double dt) {
    auto& flight = *flight_;
    const auto previousTime = flight.elapsed;
    flight.elapsed = std::min(flight.elapsed + dt, FlightDuration);
    const auto progress = flight.elapsed / FlightDuration;
    y_ = flightHeight(flight.initialHeight, progress);
    jumpBuffer_ = std::max(0.0, jumpBuffer_ - dt);

    const bool midpoint = previousTime < FlightDuration / 2 && flight.elapsed >= FlightDuration / 2;
    if (midpoint) {
        // Align the new road with the incoming velocity and keep the view aimed in the same direction.
        const auto heading = std::atan2(vx_, vz_);
        vz_ = speed();
        vx_ = x_ = 0;
        yaw_ -= heading;
        skyYawOffset_ += heading;
        position_ = bestDistance_ = 0;
    }
    if (progress >= 0.5) {
        z_ = (flight.elapsed - FlightDuration) * vz_;
    } else {
        x_ += vx_ * dt;
        z_ += vz_ * dt;
    }
    if (progress == 1) {
        flight_.reset();
        grounded_ = true;
        coyote_ = CoyoteTime;
        still_ = vy_ = 0;
        return RunEvent::Land;
    }
    return midpoint ? RunEvent::NextStage : RunEvent::None;
}

RunEvent Runner::step(Course& course, double dt, double forward, double strafe, bool heldJump) {
    if (respawn_) return stepRespawn(course, dt);
    if (flight_) return fly(dt);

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

    if (surface && surface->launchPad && y_ >= surface->y - DeckMargin) {
        position_ = bestDistance_ = TourStageLength;
        return RunEvent::LaunchPad;
    }
    const bool onCourse = contact.overTrack && y_ >= MinPlatformY;
    if (onCourse) {
        position_ = contact.segment->launchPad ? TourStageLength
            : std::min(contact.segment->end, contact.segment->start + contact.point.along);
        bestDistance_ = std::max(bestDistance_, position_);
    }
    if (const auto* obstacle = hitObstacle(contact, y_)) {
        position_ = contact.segment->start + obstacle->along;
        return RunEvent::Obstacle;
    }
    if (onCourse) course.advance(bestDistance_);
    if (y_ < FallThreshold) return RunEvent::Fall;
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
