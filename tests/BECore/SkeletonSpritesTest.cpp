#include <BECore/Skeleton2D/SkeletonBatch.h>
#include <BECore/Skeleton2D/SkeletonSprites.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/RecordingRenderer.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kAtlasWidth = 256;
        constexpr uint32_t kAtlasHeight = 128;

        /// The rectangle of `Arm` in the atlas: the uvs of the tests below are written out by hand from it
        constexpr Rect kArmRect{16.0f, 32.0f, 64.0f, 32.0f};

        /// Sprites of the arm skeleton cut from one atlas, except `Hand`, which has no entry
        class SkeletonSpritesTest : public ::testing::Test {
        protected:
            void SetUp() override {
                _atlas = ResourceHandle<ITexture>(MakeTexture(_renderer, kAtlasWidth, kAtlasHeight));
            }

            SkeletonSource Resolve(PoolString name) {
                ++_calls;
                if (name == "Plate"_intern) {
                    return {_atlas, Rect{}};
                }
                if (name == "Arm"_intern) {
                    return {_atlas, kArmRect};
                }
                if (name == "ArmGold"_intern) {
                    return {_atlas, Rect{0.0f, 0.0f, 128.0f, 64.0f}};
                }
                return {};
            }

            RecordingRenderer _renderer;
            ResourceHandle<ITexture> _atlas;
            uint32_t _calls = 0;
        };

        /// The default resolver reads the `TextureLibrary` of the core services
        class SkeletonLibrarySpriteTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

    }  // namespace

    TEST_F(SkeletonSpritesTest, EveryNameTheSkinsUseGetsOneIndexInTheOrderOfFirstOccurrence) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        sprites.Bind([&](PoolString name) { return Resolve(name); });

        // Skin 0 names Plate, Arm and Hand in that order; the gold skin adds ArmGold, and Arm is not counted twice
        EXPECT_EQ(sprites.FindSprite("Plate"_intern), 0u);
        EXPECT_EQ(sprites.FindSprite("Arm"_intern), 1u);
        EXPECT_EQ(sprites.FindSprite("ArmGold"_intern), 3u);
        EXPECT_EQ(_calls, 4u);
        EXPECT_EQ(sprites.GetResolved(), 3u);
        EXPECT_EQ(sprites.GetSpriteCount(), 4u);
        EXPECT_EQ(sprites.GetName(3), "ArmGold"_intern);
    }

    TEST_F(SkeletonSpritesTest, TheUvsAreTheRectOverTheWholeTexture) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        sprites.Bind([&](PoolString name) { return Resolve(name); });

        const SkeletonSprite& arm = sprites.GetSprite(sprites.FindSprite("Arm"_intern));
        EXPECT_EQ(arm.texture.Get(), _atlas.Get());
        EXPECT_FLOAT_EQ(arm.uvMin.x, 0.0625f);
        EXPECT_FLOAT_EQ(arm.uvMin.y, 0.25f);
        EXPECT_FLOAT_EQ(arm.uvMax.x, 0.3125f);
        EXPECT_FLOAT_EQ(arm.uvMax.y, 0.5f);

        // An empty rect is the whole texture
        const SkeletonSprite& plate = sprites.GetSprite(sprites.FindSprite("Plate"_intern));
        EXPECT_FLOAT_EQ(plate.uvMin.x, 0.0f);
        EXPECT_FLOAT_EQ(plate.uvMin.y, 0.0f);
        EXPECT_FLOAT_EQ(plate.uvMax.x, 1.0f);
        EXPECT_FLOAT_EQ(plate.uvMax.y, 1.0f);
    }

    TEST_F(SkeletonSpritesTest, ASpriteTheResolverCannotGiveIsMissingAndLoggedOnce) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        LogRecorder log;
        sprites.Bind([&](PoolString name) { return Resolve(name); });
        LogEvent::Flush();

        EXPECT_EQ(sprites.FindSprite("Hand"_intern), kNoSprite);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Hand"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"SkeletonSpriteSet"}), 1u);
    }

    TEST_F(SkeletonSpritesTest, ATextureWithoutSizeDoesNotResolve) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        LogRecorder log;
        const ResourceHandle<ITexture> empty(MakeTexture(_renderer, 0, 0));
        sprites.Bind([&](PoolString name) { return name == "Arm"_intern ? SkeletonSource{empty, Rect{}} : Resolve(name); });
        LogEvent::Flush();

        EXPECT_EQ(sprites.FindSprite("Arm"_intern), kNoSprite);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"Arm'"}), 1u);
    }

    TEST_F(SkeletonSpritesTest, ANameTheDataDoesNotUseIsNotFound) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        sprites.Bind([&](PoolString name) { return Resolve(name); });

        EXPECT_EQ(sprites.FindSprite("Elsewhere"_intern), kNoSprite);
        EXPECT_EQ(sprites.FindSprite(PoolString{}), kNoSprite);
    }

    TEST_F(SkeletonSpritesTest, ABindAgainKeepsEveryIndexAndPicksUpWhatCameBack) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        sprites.Bind([&](PoolString name) { return Resolve(name); });
        const uint32_t bindCount = sprites.GetBindCount();
        ASSERT_EQ(sprites.FindSprite("Hand"_intern), kNoSprite);

        sprites.Bind([&](PoolString name) { return name == "Hand"_intern ? SkeletonSource{_atlas, Rect{}} : Resolve(name); });

        EXPECT_NE(sprites.GetBindCount(), bindCount);
        EXPECT_EQ(sprites.FindSprite("Plate"_intern), 0u);
        EXPECT_EQ(sprites.FindSprite("Arm"_intern), 1u);
        EXPECT_EQ(sprites.FindSprite("Hand"_intern), 2u);
        EXPECT_EQ(sprites.FindSprite("ArmGold"_intern), 3u);
        EXPECT_EQ(sprites.GetResolved(), 4u);
    }

    TEST_F(SkeletonSpritesTest, AReleaseKeepsTheIndicesAndALaterBuildDrawsNothing) {
        const SkeletonData data = MakeArmSkeleton();
        SkeletonSpriteSet sprites(data);
        sprites.Bind([&](PoolString name) { return Resolve(name); });
        SkeletonPose pose(data);
        pose.ResetToSetup();
        pose.ComputeWorld();
        SkeletonBatchBuilder builder(data, sprites);
        builder.Build(pose, Affine2D{});
        ASSERT_FALSE(builder.Runs().empty());
        const uint32_t bindCount = sprites.GetBindCount();
        LogRecorder log;

        sprites.Release();
        builder.Build(pose, Affine2D{});

        EXPECT_EQ(sprites.GetResolved(), 0u);
        EXPECT_NE(sprites.GetBindCount(), bindCount);
        EXPECT_EQ(sprites.FindSprite("Arm"_intern), kNoSprite);
        EXPECT_TRUE(builder.Runs().empty());
        EXPECT_EQ(_atlas->GetRefCount(), 1) << "the set let go of the texture";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"SkeletonSpriteSet"}), 0u);

        // The names are the same ones: a bind brings the sprites back where they were
        sprites.Bind([&](PoolString name) { return Resolve(name); });
        EXPECT_EQ(sprites.FindSprite("Arm"_intern), 1u);
    }

    TEST_F(SkeletonLibrarySpriteTest, TheLibraryResolverAnswersEmptyForAnUnknownName) {
        const SkeletonSource source = ResolveLibrarySprite("NoSuchSpriteInTheLibrary"_intern);
        EXPECT_FALSE(source.texture);
    }

}  // namespace BECore::Tests
