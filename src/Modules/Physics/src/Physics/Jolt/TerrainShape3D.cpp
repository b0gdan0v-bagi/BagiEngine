#include "TerrainShape3D.h"

// Jolt.h comes first: every other Jolt header relies on what it defines
// clang-format off
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
// clang-format on
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/Profiler.h>
#include <Physics/Internal/PhysicsRules.h>
#include <Physics/Jolt/JoltRuntime.h>
#include <TaskSystem/Awaitables.h>
#include <TaskSystem/TaskManager.h>
#include <cmath>

namespace BECore {

    namespace {

        /// How far Jolt's compressed samples of a height field may be off those the ground is drawn with
        constexpr float kMaxHeightErrorMetres = 0.002f;

    }  // namespace

    String DescribeTerrainOutOfReach3D() {
        return Format("the terrain reaches farther than {} m from its body, or is not a number", PhysicsLimits::kMaxMetres);
    }

    TerrainShapeResult3D MakeTerrainShape3D(const HeightField& field, float unitsPerMeter) {
        BE_PROFILE_SCOPE("MakeTerrainShape3D");
        const float metresPerUnit = 1.0f / unitsPerMeter;
        const uint32_t side = field.Side();
        const Vec2 spacing = field.Spacing();
        float highest = 0.0f;
        for (const float height : field.Samples()) {
            highest = eastl::max(highest, std::abs(height));
        }
        const float reach = JPH::Vec3(0.5f * field.Size().x, highest, 0.5f * field.Size().y).Length() * metresPerUnit;
        // Written so that a number that is not one fails the test
        if (!(reach <= PhysicsLimits::kMaxMetres)) {
            return std::unexpected(DescribeTerrainOutOfReach3D());
        }
        if (eastl::min(spacing.x, spacing.y) * metresPerUnit < PhysicsLimits::kMinShapeMetres) {
            return std::unexpected(Format("the samples of the terrain are nearer than {} m to each other", PhysicsLimits::kMinShapeMetres));
        }

        // Jolt takes whole blocks of 2 samples, and a side is odd: one row and one column of holes, which neither the offset nor the scale counts
        const uint32_t padded = side + 1;
        JPH::HeightFieldShapeSettings settings;
        settings.mSampleCount = padded;
        settings.mOffset = JPH::Vec3(-0.5f * field.Size().x, 0.0f, -0.5f * field.Size().y) * metresPerUnit;
        settings.mScale = JPH::Vec3(spacing.x, 1.0f, spacing.y) * metresPerUnit;
        settings.mHeightSamples.resize(size_t{padded} * padded, JPH::HeightFieldShapeConstants::cNoCollisionValue);
        for (uint32_t row = 0; row < side; ++row) {
            for (uint32_t column = 0; column < side; ++column) {
                settings.mHeightSamples[size_t{row} * padded + column] = field.Sample(column, row);
            }
        }
        // In the units of the samples, which Jolt scales afterwards
        settings.mBitsPerSample = settings.CalculateBitsPerSampleForError(kMaxHeightErrorMetres * unitsPerMeter);
        const JPH::ShapeSettings::ShapeResult result = settings.Create();
        if (result.HasError()) {
            return std::unexpected(Format("Jolt makes no height field of the terrain: {}", result.GetError().c_str()));
        }
        return TerrainShape3D{result.Get(), reach};
    }

    IntrusivePtr<TerrainShapeBuild3D> TerrainShapeBuild3D::Start(IntrusivePtr<const TerrainHeights> heights, float unitsPerMeter) {
        JoltRuntime::EnsureTypes();
        IntrusivePtr<TerrainShapeBuild3D> build = New<TerrainShapeBuild3D>(PassKey<TerrainShapeBuild3D>{}, std::move(heights), unitsPerMeter);
        TaskManager::GetInstance().Run(MakeInBackground(build), TaskPriority::Normal, ThreadType::Background, BE_TASK_LABEL("Make terrain collider"));
        return build;
    }

    void TerrainShapeBuild3D::Make() {
        BE_MEM_TAG(Scene);
        _result = MakeTerrainShape3D(_heights->GetField(), _unitsPerMeter);
    }

    Task<void> TerrainShapeBuild3D::MakeInBackground(IntrusivePtr<TerrainShapeBuild3D> build) {
        // A single-thread build runs a task's first slice inside Run(): yielding gives the shape a slice under the frame budget
        co_await Yield();
        // The task's is the only handle left: nobody waits for this shape
        if (build->GetRefCount() == 1) {
            co_return;
        }
        build->Make();
        build->_isDone.store(true, std::memory_order_release);
    }

}  // namespace BECore
