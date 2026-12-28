#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <cmath>

namespace BECore {

    class IGpuDepthTexture;

    /**
     * @brief The depth a perspective camera wrote, and what turns it back into places: the input of a pass that follows the lit one
     *
     * The projection is that of `Camera3D::ProjectionMatrix()`, a perspective one; these functions do not hold for another. A texel holds 0 at the
     * near plane and 1 at the far one, not linearly between (LinearViewDepth()), and row 0 is the top of the picture. Exactly 1 is no geometry: the
     * sky and the background. Of what Renderer3D draws, a mesh writes its depth, a translucent one too; a billboard and the sky do not, and neither
     * does a pixel that a cutout discards. The functions below and those of `config/shaders/SceneDepth.slangh` are one definition in two
     * languages; the engine calls none of them, they are the reference for the tests.
     */
    struct SceneDepth {
        IGpuDepthTexture* texture = nullptr;  ///< not owned
        float nearPlane = 0.0f;               ///< above 0
        float farPlane = 0.0f;                ///< beyond the near plane
        float tanHalfFovY = 0.0f;             ///< tan of half the vertical field of view
        float aspect = 0.0f;                  ///< width over height
    };

    /// The stored depths a view normal is made of: those of a texel and of the four beside it, as they lie on the screen
    struct SceneDepthNeighbourhood {
        float center = 1.0f;
        float left = 1.0f;
        float right = 1.0f;
        float up = 1.0f;
        float down = 1.0f;
    };

    /// The distance along the view direction, in world units, of the stored depth @p depth
    [[nodiscard]] constexpr float LinearViewDepth(float depth, const SceneDepth& scene) {
        return scene.farPlane * scene.nearPlane / (scene.farPlane - depth * (scene.farPlane - scene.nearPlane));
    }

    /// The point of view space (right-handed, Y up, the camera at the origin looking down -Z) that the stored depth @p depth at @p uv of the
    /// picture is of
    [[nodiscard]] constexpr Vec3 ViewPosition(const Vec2& uv, float depth, const SceneDepth& scene) {
        const float x = (uv.x * 2.0f - 1.0f) * scene.tanHalfFovY * scene.aspect;
        const float y = (1.0f - uv.y * 2.0f) * scene.tanHalfFovY;
        return Vec3(x, y, -1.0f) * LinearViewDepth(depth, scene);
    }

    namespace Details {

        /// The step along one axis of the screen from @p center to whichever neighbour is nearer to it in linear depth, pointing from @p uv - @p step
        /// to @p uv + @p step: a neighbour across a silhouette would tilt the normal. A neighbour that is no geometry or off the picture (where a
        /// sampler gives the edge texel again, which would win with a difference of 0) is not taken; 0 when neither is left
        [[nodiscard]] inline Vec3 ViewTangent(const Vec2& uv, const Vec2& step, float before, float after, const Vec3& center, const SceneDepth& scene) {
            const Vec2 beforeUv{uv.x - step.x, uv.y - step.y};
            const Vec2 afterUv{uv.x + step.x, uv.y + step.y};
            const auto onPicture = [](const Vec2& at) { return at.x >= 0.0f && at.y >= 0.0f && at.x <= 1.0f && at.y <= 1.0f; };
            const bool hasBefore = before < 1.0f && onPicture(beforeUv);
            const bool hasAfter = after < 1.0f && onPicture(afterUv);
            const float distance = -center.z;
            const bool takesAfter = hasAfter && (!hasBefore || std::abs(LinearViewDepth(after, scene) - distance) < std::abs(LinearViewDepth(before, scene) - distance));
            Vec3 tangent;
            if (takesAfter) {
                tangent = ViewPosition(afterUv, after, scene) - center;
            } else if (hasBefore) {
                tangent = center - ViewPosition(beforeUv, before, scene);
            }
            return tangent;
        }

    }  // namespace Details

    /**
     * @brief The unit normal, in view space and towards the camera, of the surface at @p uv, from the depths around it: the geometric one, which
     * knows no normal map
     *
     * @p texelSize is one texel of the depth texture in UV and @p depths.center is below 1 (the background has no surface). Where an axis has no
     * neighbour to take, or the two steps span no plane, the normal is +Z, towards the camera.
     */
    [[nodiscard]] inline Vec3 ViewNormal(const Vec2& uv, const Vec2& texelSize, const SceneDepthNeighbourhood& depths, const SceneDepth& scene) {
        const Vec3 center = ViewPosition(uv, depths.center, scene);
        const Vec3 across = Details::ViewTangent(uv, Vec2{texelSize.x, 0.0f}, depths.left, depths.right, center, scene);
        // Up the screen is towards row 0
        const Vec3 upward = Details::ViewTangent(uv, Vec2{0.0f, -texelSize.y}, depths.down, depths.up, center, scene);
        const Vec3 normal = Cross(across, upward);
        const float lengthSquared = normal.LengthSquared();
        return lengthSquared > 0.0f ? normal * (1.0f / std::sqrt(lengthSquared)) : Vec3(0.0f, 0.0f, 1.0f);
    }

}  // namespace BECore
