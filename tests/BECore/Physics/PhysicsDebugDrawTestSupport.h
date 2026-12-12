#pragma once

#include <BECore/Scene/Scene.h>
#include <Common/RecordingRenderer.h>
#include <EASTL/algorithm.h>
#include <Physics/PhysicsDebugDraw.h>
#include <box2d/types.h>
#include <cmath>
#include <gtest/gtest.h>

/**
 * @file PhysicsDebugDrawTestSupport.h
 * @brief What the tests of the debug draws of the 2D and the 3D world share
 */

namespace BECore::Tests {

    inline bool IsColor(const Color& color, b2HexColor expected) {
        const uint32_t value = static_cast<uint32_t>(expected);
        return color.r == ((value >> 16) & 0xFF) && color.g == ((value >> 8) & 0xFF) && color.b == (value & 0xFF) && color.a == 255;
    }

    inline size_t CountColor(const Vector<GeometryVertex>& vertices, b2HexColor color) {
        return static_cast<size_t>(eastl::count_if(vertices.begin(), vertices.end(), [color](const GeometryVertex& vertex) { return IsColor(vertex.color, color); }));
    }

    /// True when every vertex of @p vertices has one of its colour in @p others, near it
    inline bool IsCovered(const Vector<GeometryVertex>& vertices, const Vector<GeometryVertex>& others) {
        constexpr float kTolerance = 0.1f;
        return eastl::all_of(vertices.begin(), vertices.end(), [&others](const GeometryVertex& vertex) {
            return eastl::any_of(others.begin(), others.end(), [&vertex](const GeometryVertex& other) {
                return std::abs(vertex.x - other.x) <= kTolerance && std::abs(vertex.y - other.y) <= kTolerance && vertex.color.r == other.color.r && vertex.color.g == other.color.g &&
                       vertex.color.b == other.color.b;
            });
        });
    }

    /// Draws @p scene into @p renderer; the vertices of what that added to the frame, which is one untextured geometry call or nothing
    inline Vector<GeometryVertex> DrawDebugFrame(RecordingRenderer& renderer, Scene& scene) {
        renderer.ClearCalls();
        scene.Draw();
        if (renderer.calls.empty()) {
            return {};
        }
        EXPECT_EQ(renderer.calls.size(), 1u);
        const DrawCall& call = renderer.calls.front();
        EXPECT_EQ(call.kind, DrawKind::Geometry);
        EXPECT_EQ(call.texture, nullptr);
        return call.vertices;
    }

    /// Switches the debug draw of the process on with its default layers, and puts the switch back as it was
    class ScopedDebugDraw {
    public:
        ScopedDebugDraw() : _before(PhysicsDebugDraw::GetInstance().GetOptions()) {
            PhysicsDebugDraw::GetInstance().GetOptions() = {};
            PhysicsDebugDraw::GetInstance().GetOptions().enabled = true;
        }
        ~ScopedDebugDraw() {
            PhysicsDebugDraw::GetInstance().GetOptions() = _before;
        }

        ScopedDebugDraw(const ScopedDebugDraw&) = delete;
        ScopedDebugDraw& operator=(const ScopedDebugDraw&) = delete;

        PhysicsDebugDrawOptions* operator->() const {
            return &PhysicsDebugDraw::GetInstance().GetOptions();
        }

    private:
        PhysicsDebugDrawOptions _before;
    };

}  // namespace BECore::Tests
