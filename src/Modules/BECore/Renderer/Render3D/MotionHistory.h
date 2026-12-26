#pragma once

#include <BECore/Math/Mat4.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Renderer/Render3D/MotionVectors.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The transform and the pose each MeshInstance::motionId had at the previous moment. Needs no device.
     *
     * Each picture begins with Begin(), which says what the picture does with the last one (TemporalStep), and then records every instance
     * that names an id. Poses are copied. An id is one instance of a picture: of two that share one, either may be the one found.
     *
     * Allocates only while a picture holds more instances or joints than any before it.
     */
    class MotionHistory {
    public:
        struct Previous {
            Mat4 model;
            Span<const Mat4> joints;  ///< empty for a static mesh; valid until the next Begin()
        };

        /// Commit: what was recorded since the last Begin() is the previous moment now, and an id not recorded then is gone. Repeat: the
        /// previous moment stays, and what was recorded is recorded anew. Drop: nothing is remembered
        void Begin(TemporalStep step);

        /// Remembers an instance of this picture; @p joints is empty for a static mesh. Instances next to each other that name one span keep
        /// one copy of it
        void Record(uint64_t id, const Mat4& model, Span<const Mat4> joints);

        /// What the previous moment recorded under @p id. Quickest when asked before the Record() of the same instance, in an order that
        /// stays from picture to picture
        [[nodiscard]] Optional<Previous> Find(uint64_t id);

        /// Every position of the scene lost @p offset
        void ShiftOrigin(const Vec3& offset);

    private:
        struct Entry {
            uint64_t id = 0;
            Mat4 model;
            uint32_t firstJoint = 0;
            uint32_t jointCount = 0;
        };

        struct Moment {
            Vector<Entry> entries;
            Vector<Mat4> joints;
        };

        [[nodiscard]] const Entry* FindEntry(uint64_t id);

        Moment _current;
        Moment _previous;
        Vector<uint32_t> _byId;      ///< indices into _previous.entries in the order of their ids; made at the first Find() that needs it
        Span<const Mat4> _lastPose;  ///< of the caller, the one the last Record() of this picture copied; compared, never followed
        uint32_t _lastPoseAt = 0;
    };

}  // namespace BECore
