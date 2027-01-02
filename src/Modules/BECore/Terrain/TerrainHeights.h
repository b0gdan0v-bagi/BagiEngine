#pragma once

#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Terrain/HeightField.h>
#include <utility>

namespace BECore {

    /// The height field of a tile as it was made, which nothing changes: a tile whose ground changes takes another object. So a pool thread may read
    /// one while the main thread draws it or lets go of it, and the same object is the same ground
    class TerrainHeights final : public RefCountedAtomic {
    public:
        explicit TerrainHeights(HeightField field) : _field(std::move(field)) {}

        [[nodiscard]] const HeightField& GetField() const {
            return _field;
        }

    private:
        const HeightField _field;
    };

}  // namespace BECore
