#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <algorithm>
#include <cmath>
#include <numbers>

namespace BECore {

    /// The wind of one picture (Scene3D::wind). It bends the instances that InstanceBatches::Bend() gave a bend, from their root, the same in
    /// the picture and in the shadow map
    struct Wind3D {
        float yawRadians = 0.0f;     ///< where it blows: 0 toward +X, positive turns toward -Z
        float strength = 0.0f;       ///< 0 or less: no wind
        float gusts = 0.5f;          ///< 0 to 1: the share of the strength that the gusts add and take away
        float gustSize = 10.0f;      ///< metres from one gust to the next; 0 or less: no gusts
        float gustSpeed = 4.0f;      ///< metres a second the gusts travel downwind
        float swayFrequency = 0.8f;  ///< swings a second of each plant
        double time = 0.0;           ///< seconds
        /// The place of the zero the world positions are counted from (Scene::GetOrigin()): the gusts travel over places, so they do not jump when
        /// that zero moves
        Vec3d origin;
    };

    /// Wind3D as the shaders read it (`config/shaders/Wind.slangh`); all zero is no wind
    struct WindConstants {
        Vec4 wind;       ///< x, y: the unit direction in the world's XZ plane; z: the strength; w: the gusts, 0 to 1
        Vec4 windPhase;  ///< x: the turn of the gusts, y: that of the sway, both 0 to 1; z: gusts to a metre; w is not read
    };

    /// The share of the strength by which a plant swings on its own
    constexpr float kWindSwayShare = 0.25f;

    /// The unit direction a wind of @p yawRadians blows toward
    [[nodiscard]] inline Vec3 WindDirection(float yawRadians) {
        return {std::cos(yawRadians), 0.0f, -std::sin(yawRadians)};
    }

    /// The turns are taken from the time and the origin in double, so that a long run moves as smoothly as a new one. A value that is not finite, or a
    /// strength not above 0, is no wind
    [[nodiscard]] inline WindConstants MakeWindConstants(const Wind3D& wind) {
        const bool gusty = wind.gustSize > 0.0f;
        const float perMetre = gusty ? 1.0f / wind.gustSize : 0.0f;
        const Vec3 direction = WindDirection(wind.yawRadians);
        // How far downwind the zero of the positions is: the shader measures from there, so the turns of that way are taken off
        const double originAlong = direction.x * wind.origin.x + direction.z * wind.origin.z;
        const double gustTurns = gusty ? wind.time * wind.gustSpeed / wind.gustSize - originAlong * perMetre : 0.0;
        const double swayTurns = wind.time * wind.swayFrequency;
        const bool finite = std::isfinite(wind.yawRadians) && std::isfinite(wind.strength) && std::isfinite(wind.gusts) && std::isfinite(wind.gustSize) && std::isfinite(perMetre) &&
                            std::isfinite(gustTurns) && std::isfinite(swayTurns);
        if (!finite || !(wind.strength > 0.0f)) {
            return {};
        }
        const float gusts = gusty ? std::clamp(wind.gusts, 0.0f, 1.0f) : 0.0f;
        return {Vec4{direction.x, direction.z, wind.strength, gusts},
                Vec4{static_cast<float>(gustTurns - std::floor(gustTurns)), static_cast<float>(swayTurns - std::floor(swayTurns)), perMetre, 0.0f}};
    }

    /// Turns @p constants into those of the same wind for positions that lost @p offset (an origin shift), so that each plant is where it was
    inline void ShiftWindOrigin(WindConstants& constants, const Vec3& offset) {
        const float turns = constants.windPhase.x - (offset.x * constants.wind.x + offset.z * constants.wind.y) * constants.windPhase.z;
        constants.windPhase.x = turns - std::floor(turns);
    }

    /// The largest size the factor of WindOffset() takes at any place, time and phase: a point of bend `k` at the height `h` above its root
    /// moves by no more than `MaxWindFactor() * k * h * h`
    [[nodiscard]] inline float MaxWindFactor(const WindConstants& constants) {
        return constants.wind.z * (1.0f + constants.wind.w + kWindSwayShare);
    }

    /**
     * @brief How far a point moves in the world's XZ plane (x and z of the result). WindOffset() of `config/shaders/Wind.slangh` computes the same.
     *
     * @param root xyz: the foot of the plant in the world, which does not move; w: the plant's own turn of the sway
     * @param bend per metre, 0 for a rigid one
     * @param y the point's height in the world; at the root or below it nothing moves
     *
     * Reference of the shader for the tests, the engine does not call it.
     */
    [[nodiscard]] inline Vec2 WindOffset(const WindConstants& constants, const Vec4& root, float bend, float y) {
        constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;
        const Vec4& wind = constants.wind;
        const float along = root.x * wind.x + root.z * wind.y;
        const float gust = std::sin(kTurn * (along * constants.windPhase.z - constants.windPhase.x));
        const float sway = std::sin(kTurn * (constants.windPhase.y + root.w));
        const float factor = wind.z * (1.0f + wind.w * gust + kWindSwayShare * sway);
        const float above = std::max(0.0f, y - root.y);
        const float reach = factor * bend * above * above;
        return {wind.x * reach, wind.y * reach};
    }

}  // namespace BECore
