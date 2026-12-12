#pragma once

#include <BECore/Math/Aabb.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <limits>

namespace BECore {

    /// The box, at rest, of the vertices of a skinned mesh that one joint moves
    struct JointBounds {
        uint32_t joint = 0;
        Aabb bounds;
    };

    /// Gathers one box per joint from the vertices of one mesh
    class JointBoundsBuilder {
    public:
        /// Appends to @p boxes, which is empty and outlives the builder
        explicit JointBoundsBuilder(Vector<JointBounds>& boxes) : _boxes(boxes) {}

        /// @p joint moves the vertex at @p position
        void Add(uint8_t joint, const Vec3& position) {
            uint16_t& slot = _slots[joint];
            if (slot == 0) {
                _boxes.push_back({joint, {position, position}});
                slot = static_cast<uint16_t>(_boxes.size());
            }
            _boxes[slot - 1].bounds.Extend(position);
        }

    private:
        static constexpr size_t kJointIndices = size_t{std::numeric_limits<uint8_t>::max()} + 1;

        Vector<JointBounds>& _boxes;
        Array<uint16_t, kJointIndices> _slots{};  ///< 1 + the place of a joint in _boxes, 0 for a joint not seen
    };

}  // namespace BECore
