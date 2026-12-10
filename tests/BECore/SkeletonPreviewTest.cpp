#include <BECore/AssetViewTargets.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/AssetInspector/SkeletonPreview.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMade = "test_previewed_skeletons/made.skeleton.xml";
        constexpr const char* kMissing = "test_previewed_skeletons/missing.skeleton.xml";
        constexpr float kTolerance = 1e-3f;

        // The names of the library entries of the cases: the library is shared by the whole process
        constexpr const char* kAtlas = "SkelPrevAtlas";
        constexpr const char* kOther = "SkelPrevOther";
        constexpr const char* kBody = "SkelPrevBody";
        constexpr const char* kHand = "SkelPrevHand";
        constexpr const char* kGold = "SkelPrevGold";

        /// The target's side and what the fit leaves free on each side of the larger side of the bounds
        constexpr float kSide = static_cast<float>(SkeletonPreview::kSide);
        constexpr float kMargin = kSide * 0.05f;

        SkeletonAttachment Box(const char* name, const char* sprite, float y, float width, float height) {
            SkeletonAttachment box;
            box.name = PoolString::Intern(name);
            box.sprite = PoolString::Intern(sprite);
            box.y = y;
            box.width = width;
            box.height = height;
            return box;
        }

        /**
         * @brief `root` with a 10 x 20 body standing on it (x -5 to 5, y -20 to 0) and `tip` 20 along +X of it with a 10 x 10 hand.
         *
         * `slide` moves the root 40 along +X in a second; `ping` moves nothing and has the events `hit` at 0.5 and `late` at 0.75. Skin `gold` shows
         * the body with a sprite of another picture.
         */
        SkeletonData MakeHero() {
            SkeletonData data;
            data.name = "hero"_intern;
            data.bones.resize(2);
            data.bones[0].name = "root"_intern;
            data.bones[1].name = "tip"_intern;
            data.bones[1].parent = 0;
            data.bones[1].x = 20.0f;
            data.slots.resize(2);
            data.slots[0].name = "body"_intern;
            data.slots[0].bone = 0;
            data.slots[0].attachment = "body"_intern;
            data.slots[1].name = "hand"_intern;
            data.slots[1].bone = 1;
            data.slots[1].attachment = "hand"_intern;

            data.skins.resize(2);
            data.skins[0].name = "default"_intern;
            data.skins[0].entries.resize(2);
            data.skins[0].entries[0].slot = 0;
            data.skins[0].entries[0].attachment = Box("body", kBody, -10.0f, 10.0f, 20.0f);
            data.skins[0].entries[1].slot = 1;
            data.skins[0].entries[1].attachment = Box("hand", kHand, 0.0f, 10.0f, 10.0f);
            data.skins[1].name = "gold"_intern;
            data.skins[1].entries.resize(1);
            data.skins[1].entries[0].slot = 0;
            data.skins[1].entries[0].attachment = Box("body", kGold, -10.0f, 10.0f, 20.0f);

            SkeletonBoneTimeline slide;
            slide.bone = 0;
            slide.translate = {MakeKey(0.0f, 0.0f), MakeKey(1.0f, 40.0f)};
            data.clips.resize(2);
            data.clips[0].name = "slide"_intern;
            data.clips[0].duration = 1.0f;
            data.clips[0].boneTimelines = {slide};
            data.clips[1].name = "ping"_intern;
            data.clips[1].duration = 1.0f;
            data.clips[1].events.resize(2);
            data.clips[1].events[0].name = "hit"_intern;
            data.clips[1].events[0].time = 0.5f;
            data.clips[1].events[1].name = "late"_intern;
            data.clips[1].events[1].time = 0.75f;
            return data;
        }

        void ExpectPointNear(const Vec2& actual, const Vec2& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
        }

        struct Extent {
            float minX = 0.0f;
            float minY = 0.0f;
            float maxX = 0.0f;
            float maxY = 0.0f;
            size_t draws = 0;
        };

        /// The box around the vertices of every geometry draw of @p calls, in target pixels
        Extent ExtentOf(const Vector<DrawCall>& calls) {
            Extent extent;
            bool first = true;
            for (const DrawCall& call : calls) {
                if (call.kind != DrawKind::Geometry) {
                    continue;
                }
                ++extent.draws;
                for (const GeometryVertex& vertex : call.vertices) {
                    extent.minX = first ? vertex.x : std::fmin(extent.minX, vertex.x);
                    extent.minY = first ? vertex.y : std::fmin(extent.minY, vertex.y);
                    extent.maxX = first ? vertex.x : std::fmax(extent.maxX, vertex.x);
                    extent.maxY = first ? vertex.y : std::fmax(extent.maxY, vertex.y);
                    first = false;
                }
            }
            return extent;
        }

    }  // namespace

    /// The sprites of the library are rectangles of two pictures that load without a renderer; the current renderer makes render targets
    class SkeletonPreviewTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            CoreManager::GetResourceManager().ClearCache();
            _atlas = MakeUnique<EvictProbeSprite>(kAtlas);
            _other = MakeUnique<EvictProbeSprite>(kOther);
            for (const char* sprite : {kBody, kHand}) {
                AddSprite(sprite, kAtlas);
            }
            AddSprite(kGold, kOther);
            Put(MakeHero());
            _renderer = MakeRenderer();
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            CoreManager::GetRendererManager().SetRenderer({});
            for (const char* sprite : {kBody, kHand, kGold}) {
                CoreManager::GetTextureLibrary().Remove(PoolString::Intern(sprite));
            }
            _atlas.reset();
            _other.reset();
            CoreManager::GetResourceManager().ClearCache();
        }

        static void AddSprite(const char* name, const char* texture) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(Format("evictprobe/{}.evictprobe", texture));
            entry.srcRect = Rect{0.0f, 0.0f, 8.0f, 8.0f};
            CoreManager::GetTextureLibrary().AddOrUpdate(entry);
        }

        /// What a load of kMade answers from now on
        static void Put(SkeletonData data) {
            const PoolString path = PoolString::Intern(kMade);
            CoreManager::GetResourceManager().Evict(path.ToStringView());
            // The manager has no way to hand it a resource, and the object behind the const view is not const
            const_cast<ResourceCache&>(CoreManager::GetResourceManager().GetCache()).Put(path, SkeletonResource::Create(path, std::move(data)));
        }

        IntrusivePtr<TargetRenderer> MakeRenderer() {
            return New<TargetRenderer>(_targets);
        }

        /// Draws once and returns the geometry the pass drew
        Extent Draw(SkeletonPreview& preview) {
            _renderer->ClearCalls();
            EXPECT_NE(preview.Render(*_renderer), nullptr) << String(preview.GetProblem()).c_str();
            return ExtentOf(_renderer->calls);
        }

        /// Where the bone @p bone of @p preview has its origin
        static Vec2 OriginOf(const SkeletonPreview& preview, size_t bone) {
            return preview.GetBoneMaps()[bone].TransformPoint({0.0f, 0.0f});
        }

        TargetTally _targets;
        IntrusivePtr<TargetRenderer> _renderer;
        UniquePtr<EvictProbeSprite> _atlas;
        UniquePtr<EvictProbeSprite> _other;
    };

    TEST_F(SkeletonPreviewTest, ASkeletonThatDoesNotLoadGivesNoDataAndNoPicture) {
        LogRecorder log;
        SkeletonPreview preview(PoolString::Intern(kMissing));
        EXPECT_EQ(preview.GetData(), nullptr);
        EXPECT_EQ(preview.Render(*_renderer), nullptr);
        EXPECT_EQ(preview.GetProblem(), SkeletonPreview::kNotLoaded);
        EXPECT_TRUE(preview.GetBoneMaps().empty());
        EXPECT_EQ(preview.GetSpriteCount(), 0u);
        // Nothing to act on, and nothing crashes
        preview.SelectClip(0u);
        preview.Seek(1.0f);
        preview.Advance(1.0f);
        preview.SetSkinOn(1, true);
        EXPECT_FALSE(preview.GetClip().has_value());
    }

    TEST_F(SkeletonPreviewTest, AFileOpensPlayingItsFirstClipInALoop) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.GetData(), nullptr);
        ASSERT_EQ(preview.GetClip(), Optional<uint32_t>(0u));
        EXPECT_TRUE(preview.IsPlaying());
        ExpectPointNear(OriginOf(preview, 0), {0.0f, 0.0f});

        preview.Advance(0.25f);
        ExpectPointNear(OriginOf(preview, 0), {10.0f, 0.0f});
        ExpectPointNear(OriginOf(preview, 1), {30.0f, 0.0f});
        preview.Advance(0.5f);
        ExpectPointNear(OriginOf(preview, 0), {30.0f, 0.0f});

        // The clip loops: a quarter past its end is a quarter in
        preview.Advance(0.5f);
        EXPECT_NEAR(preview.GetTime(), 0.25f, kTolerance);
        ExpectPointNear(OriginOf(preview, 0), {10.0f, 0.0f});
    }

    TEST_F(SkeletonPreviewTest, ASeekPausesAndTheEndOfAClipIsItsLastPose) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.GetData(), nullptr);

        preview.Seek(1.0f);
        EXPECT_FALSE(preview.IsPlaying());
        EXPECT_EQ(preview.GetTime(), 1.0f);
        ExpectPointNear(OriginOf(preview, 0), {40.0f, 0.0f});
        preview.Seek(5.0f);
        EXPECT_EQ(preview.GetTime(), 1.0f);

        preview.Advance(0.25f);
        EXPECT_EQ(preview.GetTime(), 1.0f);

        preview.SetPlaying(true);
        preview.Advance(0.25f);
        EXPECT_NEAR(preview.GetTime(), 0.25f, kTolerance);
    }

    TEST_F(SkeletonPreviewTest, TheSetupPoseCanBeShownAndStaysStill) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        preview.SelectClip(std::nullopt);  // before anything was read
        preview.Advance(0.5f);

        EXPECT_FALSE(preview.GetClip().has_value());
        ExpectPointNear(OriginOf(preview, 0), {0.0f, 0.0f});
        ExpectPointNear(OriginOf(preview, 1), {20.0f, 0.0f});
    }

    TEST_F(SkeletonPreviewTest, ASkinChangesWhatTheBuilderDraws) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.GetData(), nullptr);
        EXPECT_TRUE(preview.IsSkinOn(0));
        EXPECT_FALSE(preview.IsSkinOn(1));
        // Body and hand share a picture, so one draw
        EXPECT_EQ(Draw(preview).draws, 1u);

        preview.SetSkinOn(1, true);
        EXPECT_TRUE(preview.IsSkinOn(1));
        EXPECT_EQ(Draw(preview).draws, 2u) << "the gold body is of another picture";

        preview.SetSkinOn(0, false);
        preview.SetSkinOn(7, true);
        EXPECT_TRUE(preview.IsSkinOn(0));
        EXPECT_FALSE(preview.IsSkinOn(7));

        preview.SetSkinOn(1, false);
        EXPECT_EQ(Draw(preview).draws, 1u);
    }

    TEST_F(SkeletonPreviewTest, TheSetupPoseIsFittedIntoTheTargetWithAMargin) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        const IRenderTarget* const target = preview.Render(*_renderer);
        ASSERT_NE(target, nullptr) << String(preview.GetProblem()).c_str();
        EXPECT_EQ(target->GetWidth(), SkeletonPreview::kSide);
        EXPECT_EQ(target->GetHeight(), SkeletonPreview::kSide);
        EXPECT_EQ(_renderer->passes, 1);

        // The bounds are x -5 to 25 and y -20 to 5: 30 wide, so the width takes 90% of the side and the height is centred
        const Extent setup = Draw(preview);
        EXPECT_NEAR(setup.minX, kMargin, kTolerance);
        EXPECT_NEAR(setup.maxX, kSide - kMargin, kTolerance);
        EXPECT_NEAR(setup.minY, kSide * 0.5f - 12.5f * 15.36f, kTolerance);
        EXPECT_NEAR(setup.maxY, kSide * 0.5f + 12.5f * 15.36f, kTolerance);

        // The clip leaves the box and is cut by the target: the view does not rescale
        preview.Advance(0.5f);
        const Extent moved = Draw(preview);
        EXPECT_NEAR(moved.minX, kMargin + 20.0f * 15.36f, kTolerance);
        EXPECT_GT(moved.maxX, kSide);
    }

    TEST_F(SkeletonPreviewTest, AReloadKeepsTheClipAndTheSkinsByName) {
        SkeletonData data = MakeHero();
        SkeletonPreview preview(PoolString::Intern(kMade));
        Put(data);
        preview.Reload();
        ASSERT_NE(preview.GetData(), nullptr);
        preview.SelectClip(1u);
        preview.SetSkinOn(1, true);

        // The clips swap places and a skin comes in before gold
        eastl::swap(data.clips[0], data.clips[1]);
        data.skins.insert(data.skins.begin() + 1, SkeletonSkin());
        data.skins[1].name = "plain"_intern;
        Put(data);
        preview.Reload();
        ASSERT_NE(preview.GetData(), nullptr);
        EXPECT_EQ(preview.GetClip(), Optional<uint32_t>(0u));
        EXPECT_EQ(data.clips[0].name, "ping"_intern);
        EXPECT_FALSE(preview.IsSkinOn(1));
        EXPECT_TRUE(preview.IsSkinOn(2));

        preview.SelectClip(std::nullopt);
        preview.Reload();
        ASSERT_NE(preview.GetData(), nullptr);
        EXPECT_FALSE(preview.GetClip().has_value());
    }

    TEST_F(SkeletonPreviewTest, ThePassedEventsAreKeptOncePerLoopNewestFirst) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        preview.SelectClip(1u);
        EXPECT_EQ(preview.GetPassedCount(), 0u);

        for (int step = 0; step < 4; ++step) {
            preview.Advance(0.25f);
        }
        ASSERT_EQ(preview.GetPassedCount(), 2u);
        EXPECT_EQ(preview.GetPassed(0).name, "late"_intern);
        EXPECT_EQ(preview.GetPassed(0).clip, "ping"_intern);
        EXPECT_EQ(preview.GetPassed(1).name, "hit"_intern);

        for (int step = 0; step < 4; ++step) {
            preview.Advance(0.25f);
        }
        EXPECT_EQ(preview.GetPassedCount(), 4u);

        // Only the latest are kept
        for (int step = 0; step < 40; ++step) {
            preview.Advance(0.25f);
        }
        EXPECT_EQ(preview.GetPassedCount(), SkeletonPreview::kEventRing);
        EXPECT_EQ(preview.GetPassed(0).name, "late"_intern);

        preview.SelectClip(0u);
        EXPECT_EQ(preview.GetPassedCount(), 0u);
    }

    TEST_F(SkeletonPreviewTest, ASpriteTheLibraryLacksIsCountedAndFoundAgainWhenTheLibraryChanges) {
        CoreManager::GetTextureLibrary().Remove(PoolString::Intern(kHand));
        SkeletonPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.GetData(), nullptr);
        EXPECT_EQ(preview.GetResolvedCount(), 0u) << "bound at the first Render";
        EXPECT_NE(preview.Render(*_renderer), nullptr);

        EXPECT_EQ(preview.GetSpriteCount(), 3u);
        EXPECT_EQ(preview.GetResolvedCount(), 2u);
        uint32_t missing = 0;
        for (uint32_t i = 0; i < preview.GetSpriteCount(); ++i) {
            if (!preview.IsSpriteResolved(i)) {
                ++missing;
                EXPECT_EQ(preview.GetSpriteName(i), PoolString::Intern(kHand));
            }
        }
        EXPECT_EQ(missing, 1u);

        AddSprite(kHand, kAtlas);
        EXPECT_NE(preview.Render(*_renderer), nullptr);
        EXPECT_EQ(preview.GetResolvedCount(), 3u);
    }

    TEST_F(SkeletonPreviewTest, ASkeletonWithNoSpriteTheLibraryHasHasNothingToFitTo) {
        for (const char* sprite : {kBody, kHand}) {
            CoreManager::GetTextureLibrary().Remove(PoolString::Intern(sprite));
        }
        SkeletonPreview preview(PoolString::Intern(kMade));
        EXPECT_EQ(preview.Render(*_renderer), nullptr);
        EXPECT_EQ(preview.GetProblem(), SkeletonPreview::kNothingToFit);
        EXPECT_EQ(_targets.asked, 0) << "no target for a picture that is not there";
        EXPECT_NE(preview.GetData(), nullptr);
    }

    TEST_F(SkeletonPreviewTest, AnotherRendererTakesTheTargetAndTheTexturesOfTheFirst) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        ASSERT_NE(preview.Render(*_renderer), nullptr);
        EXPECT_EQ(_targets.alive, 1);
        const int waits = _renderer->waitIdleCalls;

        // The first renderer is still the current one: what it may be drawing is waited for before the pictures go
        const IntrusivePtr<TargetRenderer> second = MakeRenderer();
        EXPECT_NE(preview.Render(*second), nullptr);
        EXPECT_EQ(_targets.asked, 2);
        EXPECT_EQ(_targets.alive, 1);
        EXPECT_GT(_renderer->waitIdleCalls, waits);
        EXPECT_EQ(preview.GetResolvedCount(), 3u) << "bound again for the new renderer";
    }

    TEST_F(SkeletonPreviewTest, ARendererThatMakesNoTargetIsNotAskedInEveryFrame) {
        _renderer->refuses = true;
        SkeletonPreview preview(PoolString::Intern(kMade));
        for (int frame = 0; frame < 3; ++frame) {
            EXPECT_EQ(preview.Render(*_renderer), nullptr);
            EXPECT_EQ(preview.GetProblem(), SkeletonPreview::kNoTarget);
        }
        EXPECT_EQ(_targets.asked, 1);

        _renderer->refuses = false;
        preview.ReleaseTarget();
        EXPECT_NE(preview.Render(*_renderer), nullptr);
        EXPECT_EQ(_targets.asked, 2);
        EXPECT_TRUE(preview.GetProblem().empty());
    }

    TEST_F(SkeletonPreviewTest, ThePictureIsDrawnInOnePassAndTheRendererIsLeftAsItWas) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        _renderer->SetOpacity(0.5f);
        _renderer->SetViewTransform(ViewTransform{2.0f, 3.0f, 4.0f});
        _renderer->ClearCalls();
        const IRenderTarget* const target = preview.Render(*_renderer);
        ASSERT_NE(target, nullptr);

        EXPECT_EQ(_renderer->passes, 1);
        EXPECT_EQ(_renderer->bound, nullptr);
        EXPECT_EQ(_renderer->GetOpacity(), 0.5f);
        EXPECT_EQ(_renderer->GetViewTransform().scale, 2.0f);
        EXPECT_EQ(_renderer->GetViewTransform().offsetX, 3.0f);
        // The positions are pixels of the target, whatever the window's view transform was
        EXPECT_NEAR(ExtentOf(_renderer->calls).minX, kMargin, kTolerance);
    }

    TEST_F(SkeletonPreviewTest, TheTargetIsGivenBackWithThePreview) {
        {
            SkeletonPreview preview(PoolString::Intern(kMade));
            ASSERT_NE(preview.Render(*_renderer), nullptr);
            EXPECT_EQ(_targets.alive, 1);
            const int waits = _renderer->waitIdleCalls;
            preview.Reload();
            EXPECT_GT(_renderer->waitIdleCalls, waits) << "the textures go after the renderer is idle";
            EXPECT_NE(preview.Render(*_renderer), nullptr);
        }
        EXPECT_EQ(_targets.alive, 0);
    }

    TEST_F(SkeletonPreviewTest, ASteadyFrameAllocatesNothingInThePreview) {
        SkeletonPreview preview(PoolString::Intern(kMade));
        preview.SetSkinOn(1, true);
        const auto frame = [&] {
            preview.Advance(0.25f);
            preview.Render(*_renderer);
        };
        // Two turns of the clip: the recorder has the storage of an equal frame
        for (int i = 0; i < 8; ++i) {
            _renderer->ClearCalls();
            frame();
        }
        _renderer->ClearCalls();
        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
