#pragma once

#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <BECore/Renderer/Render3D/Scene3D.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// One instanced draw: a run of InstanceBatches::Instances() that shares what the pass binds
    struct InstanceBatch {
        Mesh* mesh = nullptr;
        ITexture* texture = nullptr;  ///< null: the instances have none; always null in a shadow draw, which binds none
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
        ITexture* normalMap = nullptr;  ///< as `texture`
        bool surface = false;           ///< a surface material (Material); always false in a shadow draw
        bool doubleSided = false;       ///< drawn without culling, in both passes
        bool skinned = false;           ///< the mesh is: its instances read Joints() from params.x on
    };

    /**
     * @brief Turns the instances of a Scene3D into one array of InstanceData and the instanced draws over it. Needs no device.
     *
     * Instances without a mesh are left out. Those with an opaque tint or an alpha cutoff come first, gathered by mesh, within a mesh by sidedness
     * (so that the shadow pass has one draw for each of the two) and within that by (texture, normal map, surface): each level in the order of its
     * first instance, list order within a group. The others follow in list order, so that blending sees the order of the list.
     *
     * The order is kept between builds and made again only when the sequence of what decides it changed (mesh, texture, normal map, surface,
     * sidedness, opaque); otherwise models, tints, rects, params and joint matrices are written in place, and the build allocates nothing.
     *
     * The joint matrices of the skinned instances are copied into one array, a span once for the skinned instances that follow each other in the
     * list with it, and InstanceData::params.x says where an instance's own begin. A skinned instance is always a surface one.
     */
    class InstanceBatches {
    public:
        /// @return whether the order was made again
        bool Build(Span<const MeshInstance> instances);

        /// In draw order; both lists of draws are runs of this one array
        [[nodiscard]] Span<const InstanceData> Instances() const {
            return {_data.data(), _data.size()};
        }
        /// Runs of one mesh, texture, normal map, surface and sidedness
        [[nodiscard]] Span<const InstanceBatch> LitDraws() const {
            return {_litDraws.data(), _litDraws.size()};
        }
        /// Runs of one mesh and sidedness
        [[nodiscard]] Span<const InstanceBatch> ShadowDraws() const {
            return {_shadowDraws.data(), _shadowDraws.size()};
        }
        /// The joint matrices of every skinned instance; empty without one
        [[nodiscard]] Span<const Mat4> Joints() const {
            return {_joints.data(), _joints.size()};
        }

    private:
        /// What of an instance decides its place. The pointers of an earlier build are compared, never followed.
        struct Key {
            Mesh* mesh = nullptr;
            ITexture* texture = nullptr;
            ITexture* normalMap = nullptr;
            bool surface = false;
            bool doubleSided = false;
            bool opaque = false;
            bool skinned = false;

            bool operator==(const Key&) const = default;
        };

        /// An opaque instance while the order is being made
        struct Gathered {
            Key key;
            uint32_t index = 0;       ///< in the list
            uint32_t meshFirst = 0;   ///< the first index of its mesh
            uint32_t sideFirst = 0;   ///< the first index of its mesh and sidedness
            uint32_t groupFirst = 0;  ///< the first index of its whole group
        };

        [[nodiscard]] static Key KeyOf(const MeshInstance& instance);
        [[nodiscard]] bool HasSameKeys(Span<const MeshInstance> instances) const;
        void MakeOrder(Span<const MeshInstance> instances);
        /// Fills `_joints` and says in `_firstJoints` where those of each instance of the list begin
        void GatherJoints(Span<const MeshInstance> instances);
        /// Gives every element of `_gathered` the first indices of its groups
        void FindFirsts();

        Vector<Key> _keys;
        Vector<uint32_t> _order;  ///< the list index of each element of _data
        Vector<InstanceData> _data;
        Vector<InstanceBatch> _litDraws;
        Vector<InstanceBatch> _shadowDraws;
        Vector<Gathered> _gathered;
        Vector<Mat4> _joints;
        Vector<uint32_t> _firstJoints;  ///< by list index; 0 for a static instance
    };

}  // namespace BECore
