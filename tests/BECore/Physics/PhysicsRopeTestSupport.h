#pragma once

#include <BECore/Physics/PhysicsSceneTestSupport3D.h>
#include <Physics/Components/RopeComponent.h>

namespace BECore::Tests {

    /// A node at (@p x, @p y, 0) that pins hold on to
    inline String Peg(StringView name, float x, float y, StringView transform = {}, StringView children = {}) {
        return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}" y="{}" {}>{}</component></components></node>)", name, x, y, transform, children);
    }

    /// A node `Rope` with a rope of the attributes @p attributes, pinned to the nodes @p start and @p end; an empty name leaves an end free
    inline String Rope(StringView start, StringView end, StringView attributes = {}) {
        return Format(R"(<node name="Rope"><components><component type="RopeComponent" {}><start node="{}"/><end node="{}"/></component></components></node>)", attributes, start, end);
    }

    inline float Distance(const Vec3& first, const Vec3& second) {
        const Vec3 delta{first.x - second.x, first.y - second.y, first.z - second.z};
        return std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
    }

}  // namespace BECore::Tests
