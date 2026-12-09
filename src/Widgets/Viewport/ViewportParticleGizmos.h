#pragma once

#include <BECore/Math/Rect.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Particles/ParticleEffect.h>
#include <BECore/Types/Types.h>
#include <Widgets/Viewport/ViewportGizmos.h>

namespace BECore {

    class Scene;
    class SceneNode;

    /// Where an emitter's particles are born and how far they can get, in scene units (what ViewportParticleGizmos draws)
    struct EmitterOutline {
        ParticleShape shape = ParticleShape::Point;
        Vec2 center;       ///< the middle of the emission area: the cross of `Point`, the circle's center, the cone's apex
        Rect area;         ///< the rect particles are born in for `Rect`; the emitter's rect otherwise
        float radius = 0;  ///< the radius of `Circle`, 0 for the other shapes
        bool hasCone = false;
        Array<Vec2, 2> coneEnds;  ///< the two edges of the cone, `kEmitterConeLength` from the center; valid with `hasCone`
        Rect extent;              ///< a rectangle that holds every particle the effect can show: a worst case, not the box of the drawn ones
    };

    inline constexpr float kEmitterConeLength = 64.0f;  ///< scene units

    /**
     * @brief The outline of an effect emitting from @p area (the upright rect of the node, as the emitter takes it)
     *
     * Computed on `effect.Sanitized()`, which the simulation runs, so a field out of range gives the shapes the emitter really makes and
     * never a huge or non-finite one. The cone has no edges when `spread` covers the full circle. The extent is the emission area grown
     * on every side by the farthest a particle travels (speed and gravity over the longest life) and its largest size; it ignores the
     * direction, so it is wider than the particles usually go.
     */
    [[nodiscard]] EmitterOutline BuildEmitterOutline(const ParticleEffect& effect, const Rect& area);

    /// Draws into the window the outlines of the emitters of @p nodes, live nodes of @p scene, in target pixels of the scene's last draw through @p frame; a steady frame allocates nothing
    void DrawEmitterOutlines(const Scene& scene, Span<SceneNode* const> nodes, const ViewportFrame& frame);

}  // namespace BECore
