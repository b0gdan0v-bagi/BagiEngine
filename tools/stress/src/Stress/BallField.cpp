#include "BallField.h"

#include <EASTL/algorithm.h>
#include <cmath>
#include <numbers>

namespace BECore::Stress {

    namespace {

        constexpr float kPi = std::numbers::pi_v<float>;
        constexpr Color kBallColor{236, 164, 72, 255};
        constexpr Color kSpokeColor{120, 64, 28, 255};

    }  // namespace

    BallField::BallField(uint32_t count, const FieldView& view) : _box{kBoxMarginX, kBoxMarginY, view.width - 2.0f * kBoxMarginX, view.height - 2.0f * kBoxMarginY} {
        const float balls = static_cast<float>(eastl::max(count, 1u));
        _radius = eastl::min(kMaxBallRadius, std::sqrt(kBallFill * _box.w * _box.h / (kPi * balls)));
        // One place less than fits, so that a row that stands half a place to the side stays inside too
        _columns = static_cast<uint32_t>(eastl::max(_box.w / (kBallPitch * _radius) - 1.0f, 1.0f));
    }

    Vec2 BallField::PlaceOf(uint32_t index, StressPhysicsMode mode) const {
        const float pitch = kBallPitch * _radius;
        if (mode == StressPhysicsMode::Settled) {
            const uint32_t column = index / kColumnBalls;
            const float onShelf = static_cast<float>(2 * (index % kColumnBalls) + 1) * _radius;
            return {_box.x + static_cast<float>(column % _columns + 1) * pitch, GetShelf(column / _columns).y - onShelf};
        }
        const uint32_t row = index / _columns;
        const float shift = row % 2 == 0 ? 0.0f : 0.5f * pitch;
        return {_box.x + static_cast<float>(index % _columns + 1) * pitch + shift, _box.y + _box.h - _radius - static_cast<float>(row) * pitch};
    }

    uint32_t BallField::GetShelfCount(uint32_t balls) const {
        const uint32_t perShelf = _columns * kColumnBalls;
        return balls / perShelf + (balls % perShelf != 0 ? 1 : 0);
    }

    Rect BallField::GetShelf(uint32_t level) const {
        const float thickness = kShelfRadii * _radius;
        const float apart = thickness + (static_cast<float>(2 * kColumnBalls) + kShelfGapRadii) * _radius;
        return {_box.x, _box.y + _box.h - thickness - static_cast<float>(level) * apart, _box.w, thickness};
    }

    Vec2 ShakeOffset(uint64_t step, float radius) {
        const float turn = 2.0f * kPi * static_cast<float>(step % kShakePeriodSteps) / static_cast<float>(kShakePeriodSteps);
        // Twice up and down for each way to the side
        return {kShakeRadiiX * radius * std::sin(turn), kShakeRadiiY * radius * std::sin(2.0f * turn)};
    }

    Vector<uint8_t> MakeBallPixels(uint32_t side) {
        constexpr uint32_t kChannels = 4;
        Vector<uint8_t> pixels(static_cast<size_t>(side) * side * kChannels, 0);
        const float radius = 0.5f * static_cast<float>(side);
        const float spoke = radius / 6.0f;  // half the width of the spoke
        for (uint32_t y = 0; y < side; ++y) {
            for (uint32_t x = 0; x < side; ++x) {
                const float dx = static_cast<float>(x) + 0.5f - radius;
                const float dy = static_cast<float>(y) + 0.5f - radius;
                // The edge fades over one pixel
                const float cover = eastl::clamp(radius - std::sqrt(dx * dx + dy * dy), 0.0f, 1.0f);
                const Color color = dx > 0.0f && std::abs(dy) < spoke ? kSpokeColor : kBallColor;
                uint8_t* const pixel = pixels.data() + (static_cast<size_t>(y) * side + x) * kChannels;
                pixel[0] = color.r;
                pixel[1] = color.g;
                pixel[2] = color.b;
                pixel[3] = static_cast<uint8_t>(cover * 255.0f);
            }
        }
        return pixels;
    }

}  // namespace BECore::Stress
