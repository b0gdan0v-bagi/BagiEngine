#pragma once

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
// clang-format on
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Terrain/TerrainHeights.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/PassKey.h>
#include <TaskSystem/Task.h>
#include <atomic>
#include <expected>

/**
 * @file TerrainShape3D.h
 * @brief The height field shape of a terrain, made by the step that needs it or on a pool thread before its tile goes into the scene
 */

namespace BECore {

    /// The shape of ground around its middle, with no user data
    struct TerrainShape3D {
        JPH::Ref<JPH::Shape> shape;
        float reach = 0.0f;  ///< metres from the middle within which all of it is
    };

    /// The shape, or why there is none
    using TerrainShapeResult3D = std::expected<TerrainShape3D, String>;

    /// The error of ground that reaches too far, by itself or from where its body is
    [[nodiscard]] String DescribeTerrainOutOfReach3D();

    /// Makes the shape of @p field, which is not empty, in a world of @p unitsPerMeter. It reads nothing else and runs on any thread, so whoever asks
    /// gets the same bits. JoltRuntime::EnsureTypes() comes first
    [[nodiscard]] TerrainShapeResult3D MakeTerrainShape3D(const HeightField& field, float unitsPerMeter);

    /**
     * @brief MakeTerrainShape3D() on a pool thread, for a step to take
     *
     * Dropping the handle abandons it at any time: the task holds the request and the heights itself and writes into nothing else, and one that has
     * not begun makes nothing.
     */
    class TerrainShapeBuild3D final : public RefCountedAtomic {
    public:
        /// @p heights are not null and not empty
        [[nodiscard]] static IntrusivePtr<TerrainShapeBuild3D> Start(IntrusivePtr<const TerrainHeights> heights, float unitsPerMeter);

        TerrainShapeBuild3D(PassKey<TerrainShapeBuild3D>, IntrusivePtr<const TerrainHeights> heights, float unitsPerMeter) : _heights(std::move(heights)), _unitsPerMeter(unitsPerMeter) {}

        /// Whether it is for these very heights in a world of @p unitsPerMeter
        [[nodiscard]] bool IsOf(const IntrusivePtr<const TerrainHeights>& heights, float unitsPerMeter) const {
            return _heights == heights && _unitsPerMeter == unitsPerMeter;
        }

        /// Whether the result is there; true from then on
        [[nodiscard]] bool IsDone() const {
            return _isDone.load(std::memory_order_acquire);
        }

        /// Once IsDone()
        [[nodiscard]] const TerrainShapeResult3D& GetResult() const {
            ASSERT(IsDone());
            return _result;
        }

    private:
        static Task<void> MakeInBackground(IntrusivePtr<TerrainShapeBuild3D> build);
        /// Apart from the coroutine, which may carry no memory tag
        void Make();

        const IntrusivePtr<const TerrainHeights> _heights;
        const float _unitsPerMeter;
        TerrainShapeResult3D _result;  // written by the task before _isDone and read only after it
        std::atomic<bool> _isDone{false};
    };

}  // namespace BECore
