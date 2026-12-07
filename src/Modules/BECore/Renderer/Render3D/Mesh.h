#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Renderer/Gpu/IGpuDevice.h>
#include <BECore/Renderer/Render3D/MeshData.h>
#include <BECore/Types/Types.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace BECore {

    /// The GPU side of a MeshData: a vertex buffer and a 32-bit index buffer of one device. Release it before the device (the rule of
    /// IGpuBuffer). A skinned mesh (CreateSkinned) holds SkinnedVertex3D and is drawn in the pose of MeshInstance::joints.
    class Mesh : public RefCounted {
    public:
        Mesh(IntrusivePtr<IGpuBuffer> vertexBuffer, IntrusivePtr<IGpuBuffer> indexBuffer, uint32_t indexCount, uint32_t jointCount = 0)
            : _vertexBuffer(std::move(vertexBuffer)), _indexBuffer(std::move(indexBuffer)), _indexCount(indexCount), _jointCount(jointCount) {}

        /// Uploads @p data through @p device; empty when @p data has no triangles or a buffer could not be made
        [[nodiscard]] static IntrusivePtr<Mesh> Create(IGpuDevice& device, const MeshData& data, PoolString debugName = {}) {
            return Upload(device, AsBytes(Span<const Vertex3D>{data.vertices.data(), data.vertices.size()}), {data.indices.data(), data.indices.size()}, 0, debugName);
        }

        /// As Create(), for vertices that joints move
        [[nodiscard]] static IntrusivePtr<Mesh> CreateSkinned(IGpuDevice& device, Span<const SkinnedVertex3D> vertices, Span<const uint32_t> indices, PoolString debugName = {}) {
            // A shader reads the matrix of every joint a vertex names, whatever its weight
            uint32_t jointCount = 0;
            for (const SkinnedVertex3D& vertex : vertices) {
                for (const uint8_t joint : vertex.joints) {
                    jointCount = std::max(jointCount, joint + 1u);
                }
            }
            return Upload(device, AsBytes(vertices), indices, jointCount, debugName);
        }

        [[nodiscard]] IGpuBuffer& GetVertexBuffer() const {
            return *_vertexBuffer;
        }
        [[nodiscard]] IGpuBuffer& GetIndexBuffer() const {
            return *_indexBuffer;
        }
        /// The index type of the index buffer
        [[nodiscard]] static constexpr IndexType GetIndexType() {
            return IndexType::Uint32;
        }
        [[nodiscard]] uint32_t IndexCount() const {
            return _indexCount;
        }
        /// The joint matrices a pose of a skinned mesh has at least: one past the largest joint its vertices name. 0: a static mesh
        [[nodiscard]] uint32_t JointCount() const {
            return _jointCount;
        }

    private:
        template <typename T>
        [[nodiscard]] static Span<const std::byte> AsBytes(Span<const T> values) {
            return {reinterpret_cast<const std::byte*>(values.data()), values.size() * sizeof(T)};
        }

        [[nodiscard]] static IntrusivePtr<Mesh> Upload(IGpuDevice& device, Span<const std::byte> vertexBytes, Span<const uint32_t> indices, uint32_t jointCount, PoolString debugName) {
            if (vertexBytes.empty() || indices.empty()) {
                return {};
            }
            const Span<const std::byte> indexBytes = AsBytes(indices);
            IntrusivePtr<IGpuBuffer> vertexBuffer = device.CreateBuffer(BufferDesc{BufferUsage::Vertex, static_cast<uint32_t>(vertexBytes.size()), debugName}, vertexBytes);
            IntrusivePtr<IGpuBuffer> indexBuffer = device.CreateBuffer(BufferDesc{BufferUsage::Index, static_cast<uint32_t>(indexBytes.size()), debugName}, indexBytes);
            if (!vertexBuffer || !indexBuffer) {
                return {};
            }
            return New<Mesh>(std::move(vertexBuffer), std::move(indexBuffer), static_cast<uint32_t>(indices.size()), jointCount);
        }

        IntrusivePtr<IGpuBuffer> _vertexBuffer;
        IntrusivePtr<IGpuBuffer> _indexBuffer;
        uint32_t _indexCount = 0;
        uint32_t _jointCount = 0;
    };

}  // namespace BECore
