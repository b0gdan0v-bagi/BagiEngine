#pragma once

#include <BECore/Math/Frustum.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/InstanceBatches.h>
#include <BECore/Renderer/Render3D/InstanceSet.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// One instanced draw of a group: `instanceCount` instances from `firstInstance` of the buffer of set `set`
    struct InstanceSetDraw {
        uint32_t set = 0;  ///< in the list of sets
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
        LodFadeBorders fade;  ///< what the set's copies are kept by, when its binding fades
        bool bends = false;   ///< a wind moves the copies of the group (InstanceGroup::sway), now or not
    };

    /**
     * @brief Turns the instance sets of a Scene3D into the draws of the two passes and the counts of what they leave out. Needs no device and
     * visits no instance.
     *
     * A group is culled whole by its box, against the camera's frustum for the picture and against the light's box or every cascade for the
     * shadow map, where it casts only within the set's shadow distance; the groups that cast are casters of the cascade fit.
     *
     * The lists keep their capacity, so a build of no more draws than one before allocates nothing.
     *
     * A set with no mesh, a skinned mesh, no buffer or no group has no draw and no count.
     */
    class InstanceSetDraws {
    public:
        /// What a picture and its shadow map look through
        struct View {
            Vec3 cameraPosition;
            float tanHalfFovY = 1.0f;     ///< of the camera's vertical field of view, what a fading set's screen sizes are distances by
            Optional<Frustum> camera;     ///< none: nothing is culled, though a set's shadow distance and fade still hold
            Span<const Frustum> light{};  ///< the light's box, or one frustum per cascade; not read without a camera
            bool shadow = false;          ///< a shadow map is drawn
            /// MaxWindFactor() of the picture's wind: a group of a sway takes a box wider by so much, and its set sways; 0 for no wind
            float windFactor = 0.0f;
        };

        void Build(Span<const InstanceSet> sets, const View& view);

        [[nodiscard]] static bool IsDrawable(const InstanceSet& set);
        /// How many instances of @p group a set of @p density draws
        [[nodiscard]] static uint32_t DrawnCount(const InstanceGroup& group, float density);
        /// Appends to @p casters the boxes of the groups that cast, for the fit of the cascades; of @p view the camera's place and field of view
        /// and the wind are read
        static void AppendCasterBounds(Span<const InstanceSet> sets, const View& view, Vector<Optional<Aabb>>& casters);
        /// The box of @p group with all the wind may move of it: its own, wider in X and Z by InstanceGroup::sway times @p windFactor
        [[nodiscard]] static Aabb SwayedBounds(const InstanceGroup& group, float windFactor);

        /// By set and then by group, the order of the lists
        [[nodiscard]] Span<const InstanceSetDraw> LitDraws() const {
            return {_lit.data(), _lit.size()};
        }
        [[nodiscard]] Span<const InstanceSetDraw> ShadowDraws() const {
            return {_shadow.data(), _shadow.size()};
        }
        /// What the draws of set `i` bind (InstanceBatches::BindingOf()), for every set of the list; empty for one that is not drawable
        [[nodiscard]] Span<const InstanceBatch> Bindings() const {
            return {_bindings.data(), _bindings.size()};
        }
        /// Instances of the picture's draws
        [[nodiscard]] uint32_t DrawnInstances() const {
            return _drawn;
        }
        /// Instances the density keeps that are left out of the picture, their group out of view
        [[nodiscard]] uint32_t CulledInstances() const {
            return _culled;
        }
        /// And out of the shadow map, their group out of the light's box or past the shadow distance; 0 without a shadow
        [[nodiscard]] uint32_t CulledShadowInstances() const {
            return _culledShadow;
        }

    private:
        Vector<InstanceSetDraw> _lit;
        Vector<InstanceSetDraw> _shadow;
        Vector<InstanceBatch> _bindings;
        uint32_t _drawn = 0;
        uint32_t _culled = 0;
        uint32_t _culledShadow = 0;
    };

}  // namespace BECore
