#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The collision layers of one world: each name gets a bit of Box2D's filter at its first use
     *
     * An empty name is the layer "Default". A name past the last bit has none, so it meets nothing; that is one error until Clear().
     */
    class PhysicsLayers {
    public:
        static constexpr size_t kMaxLayers = 64;

        /// The layer a name stands for
        [[nodiscard]] static PoolString Resolve(PoolString name);

        /// The category of a shape in the layer @p name
        [[nodiscard]] uint64_t GetBit(PoolString name);
        /// The mask of a shape that meets the layers of @p names, every layer when there is none
        [[nodiscard]] uint64_t GetMask(Span<const PoolString> names);
        /// The bits the layers of @p names have, for a reader that must give no name a bit: a name without one adds nothing
        [[nodiscard]] uint64_t FindMask(Span<const PoolString> names) const;
        void Clear();

    private:
        Vector<PoolString> _names;
        bool _fullReported = false;
    };

}  // namespace BECore
