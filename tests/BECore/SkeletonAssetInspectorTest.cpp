#include <BECore/AssetViewTargets.h>
#include <BECore/AssetViewTestSupport.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Skeleton2D/SkeletonResource.h>
#include <BECore/SkeletonTest/SkeletonHeroData.h>
#include <Common/AllocCheck.h>
#include <Common/EvictProbe.h>
#include <Common/Printers.h>
#include <Widgets/AssetInspector/SkeletonAssetInspector.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kListed = "assets/inspected.skeleton.xml";
        constexpr const char* kConfigListed = "config/inspected.skeleton.xml";

        // The names of the library entries of the cases: the library is shared by the whole process
        constexpr const char* kAtlas = "SkelInspAtlas";
        constexpr const char* kOther = "SkelInspOther";
        constexpr const char* kBody = "SkelInspBody";
        constexpr const char* kHand = "SkelInspHand";
        constexpr const char* kGold = "SkelInspGold";

    }  // namespace

    /// The skeleton window over the hero skeleton, put into the resource cache, on a renderer that makes render targets
    class SkeletonAssetInspectorTest : public AssetViewTest {
    protected:
        void SetUp() override {
            AssetViewTest::SetUp();
            MakeDirectory(_dir / "config");
            WriteFile(_dir / kListed, "x");
            WriteFile(_dir / kConfigListed, "x");
            _fileSystem.Initialize();  // the folder `config` is new to the layers
            _atlas = MakeUnique<EvictProbeSprite>(kAtlas);
            _other = MakeUnique<EvictProbeSprite>(kOther);
            for (const char* sprite : {kBody, kHand}) {
                AddSprite(sprite, kAtlas);
            }
            AddSprite(kGold, kOther);
            CacheHero(kListed);
            CacheHero(kConfigListed);
            _renderer = New<TargetRenderer>(_targets);
            CoreManager::GetRendererManager().SetRenderer(_renderer);
        }

        void TearDown() override {
            AssetViewTest::TearDown();
            CoreManager::GetRendererManager().SetRenderer({});
            for (const char* sprite : {kBody, kHand, kGold}) {
                CoreManager::GetTextureLibrary().Remove(PoolString::Intern(sprite));
            }
            _atlas.reset();
            _other.reset();
        }

        static void AddSprite(const char* name, const char* texture) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(Format("evictprobe/{}.evictprobe", texture));
            entry.srcRect = Rect{0.0f, 0.0f, 8.0f, 8.0f};
            CoreManager::GetTextureLibrary().AddOrUpdate(entry);
        }

        void CacheHero(const char* path) {
            Cache(path, SkeletonResource::Create(PoolString::Intern(path), MakeHeroSkeleton(kBody, kHand, kGold)));
        }

        SkeletonPreview& Preview(StringView path = kListed) {
            const AssetInspectorWindow& window = Require(_widget->GetHost().Find(path));
            return static_cast<SkeletonAssetInspector&>(*window.inspector).GetPreview();
        }

        /// `Click` for an item of a scrolling list too, which is a window of its own to ImGui
        void ClickItem(StringView part) {
            for (const ImGuiItemRecord& item : _index.Items()) {
                if (item.visible && item.label.find(part.data(), 0, part.size()) != String::npos) {
                    ImGuiIO& io = ImGui::GetIO();
                    io.AddMousePosEvent(item.CenterX(), item.CenterY());
                    Frame();
                    io.AddMouseButtonEvent(0, true);
                    Frame();
                    io.AddMouseButtonEvent(0, false);
                    Settle();
                    return;
                }
            }
            ADD_FAILURE() << "no item '" << String(part).c_str() << "'";
        }

        /// How many geometry draws and vertices the last frame made into the target
        struct Drawn {
            size_t draws = 0;
            size_t vertices = 0;
        };

        Drawn DrawnInAFrame() {
            _renderer->ClearCalls();
            Frame();
            Drawn drawn;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Geometry) {
                    ++drawn.draws;
                    drawn.vertices += call.vertices.size();
                }
            }
            return drawn;
        }

        TargetTally _targets;
        IntrusivePtr<TargetRenderer> _renderer;
        UniquePtr<EvictProbeSprite> _atlas;
        UniquePtr<EvictProbeSprite> _other;
    };

    TEST_F(SkeletonAssetInspectorTest, TheWindowShowsWhatTheFileHoldsAndPlaysItInTheEditorsTime) {
        for (const char* path : {kListed, kConfigListed}) {
            const AssetInspectorWindow& window = Open(path);
            EXPECT_EQ(window.inspectorId.ToStringView(), PoolString(SkeletonAssetInspector::kId).ToStringView()) << path << ": a suffix wins over the kind";
            const String shown = Shown();
            for (const char* part : {"Bones: 2", "Slots: 2", "Skins: 2", "Clips: 2", "Setup pose", "slide (1.00 s)", "ping (1.00 s)", "default", "gold", "Events of the clip: 0"}) {
                EXPECT_NE(shown.find(part), String::npos) << part << " in\n" << shown.c_str();
            }
            const float before = Preview(path).GetTime();
            Frame();
            EXPECT_NEAR(Preview(path).GetTime(), before + kFrameSeconds, 1.0e-4f);
            Close(path);
        }
    }

    TEST_F(SkeletonAssetInspectorTest, AClipIsChosenAndPausedByAClickAndItsEventsAreListed) {
        Open(kListed);

        ClickItem("ping (");
        EXPECT_EQ(Preview().GetClip(), Optional<uint32_t>(1u));
        EXPECT_TRUE(Shows("Events of the clip: 2"));
        // Past the events at 0.5 s and 0.75 s
        for (int frame = 0; frame < 70; ++frame) {
            Frame();
        }
        EXPECT_GT(Preview().GetPassedCount(), 0u);
        EXPECT_TRUE(Shows("Events passed"));

        Click(kListed, "Pause");
        EXPECT_FALSE(Preview().IsPlaying());
        const float held = Preview().GetTime();
        Settle();
        EXPECT_EQ(Preview().GetTime(), held);

        // The middle of the slider
        Click(kListed, "##time");
        EXPECT_NEAR(Preview().GetTime(), 0.5f, 0.05f);

        Click(kListed, "Play");
        EXPECT_TRUE(Preview().IsPlaying());

        ClickItem("Setup pose");
        EXPECT_FALSE(Preview().GetClip().has_value());
    }

    TEST_F(SkeletonAssetInspectorTest, ThePictureIsThePreviewsTargetAndASkinChangesWhatIsDrawn) {
        Open(kListed);
        EXPECT_EQ(_targets.alive, 1);
        EXPECT_EQ(_targets.asked, 1);
        const Drawn plain = DrawnInAFrame();
        EXPECT_EQ(plain.draws, 1u);
        EXPECT_GT(plain.vertices, 0u);

        // The gold skin shows the body from another picture, which is a run of its own
        ClickItem("gold");
        EXPECT_TRUE(Preview().IsSkinOn(1));
        const Drawn gold = DrawnInAFrame();
        EXPECT_EQ(gold.draws, 2u);
        EXPECT_EQ(gold.vertices, plain.vertices);

        // The default skin cannot be taken off
        ClickItem("default");
        EXPECT_TRUE(Preview().IsSkinOn(0));
    }

    TEST_F(SkeletonAssetInspectorTest, ASpriteTheLibraryLacksIsAWarningAndTheRestStillDraws) {
        CoreManager::GetTextureLibrary().Remove(PoolString::Intern(kHand));
        Open(kListed);
        EXPECT_TRUE(Shows(kHand));
        EXPECT_EQ(_targets.alive, 1);
        EXPECT_GT(DrawnInAFrame().vertices, 0u);
    }

    TEST_F(SkeletonAssetInspectorTest, ASettledFrameWithAMissingSpriteAllocatesNothing) {
        CoreManager::GetTextureLibrary().Remove(PoolString::Intern(kHand));
        Open(kListed);
        // The recording renderer allocates per call; the sprites stay bound without it
        CoreManager::GetRendererManager().SetRenderer({});
        Settle();
        ASSERT_TRUE(Shows(kHand));
        // The index keeps a record per item and is not what is measured
        _index.Disarm();
        Settle();

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < kSteadyFrames; ++frame) {
                Frame();
            }
        });
    }

    TEST_F(SkeletonAssetInspectorTest, ASkeletonThatDidNotLoadSaysSoAndShowsNoPicture) {
        Cache(kListed, SkeletonResource::CreateFailed(PoolString::Intern(kListed)));
        Open(kListed);
        EXPECT_TRUE(Shows("could not be loaded"));
        EXPECT_EQ(_targets.asked, 0);
    }

    TEST_F(SkeletonAssetInspectorTest, AChangeOfTheFileReadsItAgain) {
        Open(kListed);
        SkeletonData changed = MakeHeroSkeleton(kBody, kHand, kGold);
        changed.clips.resize(1);
        _replacement = SkeletonResource::Create(PoolString::Intern(kListed), std::move(changed));

        ChangeFiles();

        EXPECT_TRUE(Shows("Clips: 1"));
        EXPECT_EQ(_targets.alive, 1);
        EXPECT_EQ(_targets.releasedInTheFrameThatShowedIt, 0);
    }

    TEST_F(SkeletonAssetInspectorTest, ClosingReleasesTheTargetInNoFrameThatShowedIt) {
        Open(kListed);
        ASSERT_EQ(_targets.alive, 1);
        Close(kListed);
        EXPECT_EQ(_targets.alive, 0);
        EXPECT_EQ(_targets.releasedInTheFrameThatShowedIt, 0);
    }

    TEST_F(SkeletonAssetInspectorTest, WithoutARendererTheRestWorks) {
        CoreManager::GetRendererManager().SetRenderer({});
        Open(kListed);
        EXPECT_TRUE(Shows("Clips: 2"));
        ClickItem("ping (");
        EXPECT_EQ(Preview().GetClip(), Optional<uint32_t>(1u));
    }

}  // namespace BECore::Tests
