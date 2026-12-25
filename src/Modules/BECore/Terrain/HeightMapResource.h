#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The bytes of a height map file (HeightMapLoader), there before the tile that takes them is attached
     *
     * The shape of the samples is not judged here: a tile does that. A file that cannot be read is Failed with no bytes.
     */
    class HeightMapResource : public IResource {
        BE_CLASS(HeightMapResource)
    public:
        HeightMapResource() = default;
        ~HeightMapResource() override = default;

        [[nodiscard]] static IntrusivePtr<HeightMapResource> Create(PoolString path, Vector<uint8_t> bytes);
        [[nodiscard]] static IntrusivePtr<HeightMapResource> CreateFailed(PoolString path);

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;

        /// The file as it is
        [[nodiscard]] Span<const uint8_t> GetBytes() const {
            return {_bytes.data(), _bytes.size()};
        }

    private:
        PoolString _path;
        ResourceState _state = ResourceState::Unloaded;
        Vector<uint8_t> _bytes;
    };

}  // namespace BECore
