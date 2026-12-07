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
    };

    /**
     * @brief Turns the instances of a Scene3D into one array of InstanceData and the instanced draws over it. Needs no device.
     *
     * Instances without a mesh are left out. Those with an opaque tint come first, gathered by (mesh, texture): meshes in the order of their first
     * instance, the textures of a mesh in the order of theirs, list order within a group. Those with a tint alpha below 255 follow in list order,
     * so that blending sees the order of the list.
     *
     * The order is kept between builds and made again only when the sequence of (mesh, texture, opaque) changed; otherwise models, tints and rects
     * are written in place, and the build allocates nothing.
     */
    class InstanceBatches {
    public:
        /// @return whether the order was made again
        bool Build(Span<const MeshInstance> instances);

        /// In draw order; both lists of draws are runs of this one array
        [[nodiscard]] Span<const InstanceData> Instances() const {
            return {_data.data(), _data.size()};
        }
        /// Runs of one mesh and texture
        [[nodiscard]] Span<const InstanceBatch> LitDraws() const {
            return {_litDraws.data(), _litDraws.size()};
        }
        /// Runs of one mesh
        [[nodiscard]] Span<const InstanceBatch> ShadowDraws() const {
            return {_shadowDraws.data(), _shadowDraws.size()};
        }

    private:
        /// What of an instance decides its place. The pointers of an earlier build are compared, never followed.
        struct Key {
            Mesh* mesh = nullptr;
            ITexture* texture = nullptr;
            bool opaque = false;

            bool operator==(const Key&) const = default;
        };

        /// An opaque instance while the order is being made
        struct Gathered {
            Key key;
            uint32_t index = 0;         ///< in the list
            uint32_t meshFirst = 0;     ///< the first index of its mesh
            uint32_t textureFirst = 0;  ///< the first index of its mesh and texture
        };

        [[nodiscard]] static Key KeyOf(const MeshInstance& instance);
        [[nodiscard]] bool HasSameKeys(Span<const MeshInstance> instances) const;
        void MakeOrder(Span<const MeshInstance> instances);

        Vector<Key> _keys;
        Vector<uint32_t> _order;  ///< the list index of each element of _data
        Vector<InstanceData> _data;
        Vector<InstanceBatch> _litDraws;
        Vector<InstanceBatch> _shadowDraws;
        Vector<Gathered> _gathered;
    };

}  // namespace BECore
