#pragma once

#include <BECore/File/Path.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Skeleton2D/SkeletonLoader.h>
#include <BECore/Skeleton2D/SkeletonPose.h>
#include <BECore/Skeleton2D/SkeletonSampler.h>
#include <BECore/Skeleton2D/SkeletonSkinning.h>
#include <gtest/gtest.h>
#include <initializer_list>

/**
 * The expected files of `tools/skeleton/tests` (the ctests `Bagi*Import.*` hold the importers to them), read by the engine's own loader.
 */
namespace BECore::Tests {

    inline constexpr float kImportTolerance = 1e-4f;

    /// The folder of the importers' tests in the source tree
    inline Path SkeletonToolTests() {
        return Path(__FILE__).Parent().Parent().Parent().Parent() / "tools" / "skeleton" / "tests";
    }

    /// A file the reader and the validator take with nothing to report, not even an unknown key; empty (and a failure) otherwise
    inline SkeletonData ReadCleanSkeleton(const Path& path) {
        XmlDeserializer deserializer;
        deserializer.SetDiagnostics(DiagnosticsMode::Warn);
        if (!deserializer.LoadFromFile(path)) {
            ADD_FAILURE() << path.CStr() << " does not read";
            return {};
        }
        auto skeleton = ReadSkeletonData(deserializer);
        if (!skeleton) {
            ADD_FAILURE() << path.CStr() << ": " << skeleton.error().c_str();
            return {};
        }
        deserializer.FinishLoad();
        for (const DeserializeError& warning : deserializer.GetWarnings()) {
            ADD_FAILURE() << warning.path.c_str() << ": " << warning.errorMessage.c_str();
        }
        return std::move(*skeleton);
    }

    inline SkeletonData ReadExpected(const char* file) {
        return ReadCleanSkeleton(SkeletonToolTests() / "expected" / file);
    }

    /// The world vertices of what the setup pose shows in @p slotName with @p skins on, or of @p attachmentName put there
    inline Vector<Vec2> SetupVertices(const SkeletonData& data, PoolString slotName, Span<const uint32_t> skins = {}, PoolString attachmentName = {}) {
        const Optional<uint32_t> slot = data.FindSlot(slotName);
        if (!slot) {
            ADD_FAILURE() << "no slot " << slotName.CStr();
            return {};
        }
        const SkeletonAttachment* attachment = ResolveAttachment(data, skins, *slot, attachmentName.Empty() ? data.slots[*slot].attachment : attachmentName);
        if (attachment == nullptr) {
            ADD_FAILURE() << "the slot " << slotName.CStr() << " shows nothing";
            return {};
        }
        SkeletonPose pose(data);
        pose.ComputeWorld();
        Vector<Vec2> vertices(GetAttachmentVertexCount(*attachment));
        EXPECT_TRUE(ComputeAttachmentVertices(data, pose, *slot, *attachment, {vertices.data(), vertices.size()}));
        return vertices;
    }

    inline void ExpectVertices(const Vector<Vec2>& actual, std::initializer_list<Vec2> expected) {
        ASSERT_EQ(actual.size(), expected.size());
        size_t index = 0;
        for (const Vec2 point : expected) {
            EXPECT_NEAR(actual[index].x, point.x, kImportTolerance) << "vertex " << index;
            EXPECT_NEAR(actual[index].y, point.y, kImportTolerance) << "vertex " << index;
            ++index;
        }
    }

    /// The setup pose with @p clipName of @p data sampled over it at @p time
    inline SkeletonPose Sampled(const SkeletonData& data, PoolString clipName, float time) {
        SkeletonPose pose(data);
        const Optional<uint32_t> clip = data.FindClip(clipName);
        if (!clip) {
            ADD_FAILURE() << "no clip " << clipName.CStr();
            return pose;
        }
        SampleClip(data, data.clips[*clip], time, pose, 1.0f);
        return pose;
    }

}  // namespace BECore::Tests
