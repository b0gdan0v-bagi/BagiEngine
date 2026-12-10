#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/Components/SkeletonSpriteSystem.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/ApplicationEvents.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kMount = "test_skeleton_component";
        constexpr float kStep = 0.25f;  // a power of two, so the times add up exactly
        constexpr float kTolerance = 1e-4f;
        constexpr uint32_t kTenHeroes = 10;

        // The names of the library entries of the cases: the library is shared by the whole process
        constexpr const char* kAtlas = "SkelCompAtlas";
        constexpr const char* kOther = "SkelCompOther";
        constexpr const char* kBody = "SkelCompBody";
        constexpr const char* kLate = "SkelCompLate";
        constexpr const char* kPlate = "SkelCompPlate";
        constexpr const char* kArm = "SkelCompArm";
        constexpr const char* kHand = "SkelCompHand";
        constexpr const char* kArmGold = "SkelCompArmGold";

        constexpr float kBoxWidth = 100.0f;
        constexpr float kBoxHeight = 200.0f;

        String PathOf(const char* texture) {
            return Format("evictprobe/{}.evictprobe", texture);
        }

        /// One bone, one 10 x 20 region standing on the origin, and `slide`: the bone goes 40 along +X in a second
        SkeletonData MakeSlider(const char* sprite) {
            SkeletonData data;
            data.name = "slider"_intern;
            data.bones.resize(1);
            data.bones[0].name = "root"_intern;
            data.slots.resize(1);
            data.slots[0].name = "body"_intern;
            data.slots[0].attachment = "box"_intern;

            SkeletonAttachment box;
            box.name = "box"_intern;
            box.sprite = PoolString::Intern(sprite);
            box.y = -10.0f;
            box.width = 10.0f;
            box.height = 20.0f;
            data.skins.resize(1);
            data.skins[0].name = "default"_intern;
            data.skins[0].entries.resize(1);
            data.skins[0].entries[0].slot = 0;
            data.skins[0].entries[0].attachment = box;

            SkeletonBoneTimeline slide;
            slide.bone = 0;
            slide.translate = {MakeKey(0.0f, 0.0f), MakeKey(1.0f, 40.0f)};
            data.clips.resize(1);
            data.clips[0].name = "slide"_intern;
            data.clips[0].duration = 1.0f;
            data.clips[0].boneTimelines = {slide};
            return data;
        }

        /// The arm skeleton with the sprites of this file
        SkeletonData MakeArm() {
            SkeletonData data = MakeArmSkeleton();
            for (SkeletonSkin& skin : data.skins) {
                for (SkeletonSkinEntry& entry : skin.entries) {
                    const PoolString sprite = entry.attachment.sprite;
                    entry.attachment.sprite = PoolString::Intern(sprite == "Plate"_intern ? kPlate : sprite == "Arm"_intern ? kArm : sprite == "Hand"_intern ? kHand : kArmGold);
                }
            }
            return data;
        }

        constexpr const char* kSlideTransform = R"(<component type="TransformComponent" x="10" y="20"/>)";

        /// A node with @p skeletonAttributes on its SkeletonComponent; @p rect is the attributes of its RectComponent, @p transform the whole transform component
        String Hero(const char* name, const char* skeletonAttributes, const char* transform = kSlideTransform, const char* rect = R"(width="100" height="200")") {
            return Format(R"(<node name="{}"><components>{}<component type="RectComponent" {}/>
  <component type="SkeletonComponent" {}/></components></node>)",
                          name, transform, rect, skeletonAttributes);
        }

        String SlideAttributes() {
            return Format(R"(skeleton="{}/slider.skeleton.xml" clip="slide")", kMount);
        }

        /// The geometry draws of @p calls, in order
        Vector<const DrawCall*> GeometryOf(const Vector<DrawCall>& calls) {
            Vector<const DrawCall*> geometry;
            for (const DrawCall& call : calls) {
                if (call.kind == DrawKind::Geometry) {
                    geometry.push_back(&call);
                }
            }
            return geometry;
        }

    }  // namespace

    class SkeletonComponentTest : public MountedFolderTest {
    protected:
        SkeletonComponentTest() : MountedFolderTest(kMount) {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetResourceManager().ClearCache();
            _renderer = New<RecordingRenderer>();
            _renderer->width = 800.0f;
            _renderer->height = 600.0f;
            CoreManager::GetRendererManager().SetRenderer(_renderer);
            // Both pictures are 16 x 16 and loaded from the probe's loader; every sprite of the cases is a rectangle of one of them
            _atlas = MakeUnique<EvictProbeSprite>(kAtlas);
            _other = MakeUnique<EvictProbeSprite>(kOther);
            for (const char* sprite : {kBody, kPlate, kArm, kHand}) {
                AddSprite(sprite, kAtlas);
            }
            AddSprite(kArmGold, kOther);
            WriteFile(_dir / "slider.skeleton.xml", SaveSkeletonXml(MakeSlider(kBody)));
            WriteFile(_dir / "late.skeleton.xml", SaveSkeletonXml(MakeSlider(kLate)));
            WriteFile(_dir / "arm.skeleton.xml", SaveSkeletonXml(MakeArm()));
        }

        void TearDown() override {
            _manager.Reset();
            for (const char* sprite : {kBody, kPlate, kArm, kHand, kArmGold, kLate}) {
                CoreManager::GetTextureLibrary().Remove(PoolString::Intern(sprite));
            }
            _atlas.reset();
            _other.reset();
            CoreManager::GetRendererManager().SetRenderer({});
            CoreManager::GetResourceManager().ClearCache();
            CoreManager::GetTime().Reset();
            CoreManager::GetFrameDemand().Reset();
            MountedFolderTest::TearDown();
        }

        /// A sprite of the library: the top left quarter of the picture of @p texture
        static void AddSprite(const char* name, const char* texture) {
            SpriteEntry entry;
            entry.name = PoolString::Intern(name);
            entry.texturePath = PoolString::Intern(PathOf(texture));
            entry.srcRect = Rect{0.0f, 0.0f, 8.0f, 8.0f};
            CoreManager::GetTextureLibrary().AddOrUpdate(entry);
        }

        void Load(const String& nodes) {
            const String xml = Format(R"(<SceneManager><scenes><scene type="Scene" name="Stage"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(xml.c_str()));
            _manager = New<SceneManager>();
            _manager->Deserialize(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
        }

        void Step(int frames = 1) {
            for (int i = 0; i < frames; ++i) {
                CoreManager::GetTime().Advance(kStep);
                _manager->UpdateAll();
            }
        }

        /// Draws once; the calls stay in the renderer until the next draw
        const Vector<DrawCall>& Draw() {
            _renderer->ClearCalls();
            _manager->DrawAll();
            return _renderer->calls;
        }

        Scene& GetScene() const {
            return *_manager->GetSceneByName("Stage"_intern);
        }

        SceneNode& Node(StringView name) const {
            return Require(FindNodeBelow(GetScene().GetRootNode(), name));
        }

        SkeletonComponent& Skeleton(StringView name) const {
            return Require(Node(name).GetComponent<SkeletonComponent>().Get());
        }

        /// The sets the scene keeps; 0 while no component made the system
        size_t SetCount() const {
            const SkeletonSpriteSystem* const system = GetScene().FindSystem<SkeletonSpriteSystem>();
            return system != nullptr ? system->GetSetCount() : 0;
        }

        /// How often the set of the skeleton of @p hero was bound; fails the case when it has none
        uint32_t BindCountOf(StringView hero) const {
            const SkeletonSpriteSystem* const system = GetScene().FindSystem<SkeletonSpriteSystem>();
            const SkeletonResource* const resource = Skeleton(hero).GetResource().Get();
            const SkeletonSpriteSet* const set = system != nullptr && resource != nullptr ? system->FindSet(*resource) : nullptr;
            if (set == nullptr) {
                ADD_FAILURE() << "no sprite set of " << String(hero).c_str();
                return 0;
            }
            return set->GetBindCount();
        }

        /// The first vertex of the only geometry draw: the top left corner of the region
        Vec2 TopLeft() {
            const Vector<const DrawCall*> geometry = GeometryOf(Draw());
            if (geometry.size() != 1 || geometry[0]->vertices.empty()) {
                ADD_FAILURE() << "expected one geometry draw, got " << geometry.size();
                return {};
            }
            return {geometry[0]->vertices[0].x, geometry[0]->vertices[0].y};
        }

        IntrusivePtr<RecordingRenderer> _renderer;
        IntrusivePtr<SceneManager> _manager;
        UniquePtr<EvictProbeSprite> _atlas;
        UniquePtr<EvictProbeSprite> _other;
    };

    TEST_F(SkeletonComponentTest, TheClipAdvancesByGameTimeAndTheVerticesFollow) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", SlideAttributes().c_str())));

        Step();
        // The origin is at (60, 220); the root went 10 along +X, the region's top left is (-5, -20) from it
        Vec2 corner = TopLeft();
        EXPECT_NEAR(corner.x, 65.0f, kTolerance);
        EXPECT_NEAR(corner.y, 200.0f, kTolerance);

        Step();
        corner = TopLeft();
        EXPECT_NEAR(corner.x, 75.0f, kTolerance);

        const SkeletonComponent& hero = Skeleton("Hero");
        ASSERT_EQ(hero._state.size(), 1u);
        EXPECT_EQ(hero._state[0].clip, "slide"_intern);
        EXPECT_FLOAT_EQ(hero._state[0].time, 0.5f);
        EXPECT_FALSE(hero._state[0].finished);

        CoreManager::GetTime().Hold();
        _manager->UpdateAll();
        EXPECT_NEAR(TopLeft().x, 75.0f, kTolerance) << "a paused frame moves nothing";
    }

    TEST_F(SkeletonComponentTest, ASkeletonIsOneGeometryDrawInTheDrawOrderOfTheScene) {
        const String quad = R"(<component type="QuadRendererComponent"/>)";
        const auto quadNode = [&](const char* name, int layer) {
            return Format(R"(<node name="{}" layer="{}"><components><component type="TransformComponent"/><component type="RectComponent" width="10" height="10"/>{}</components></node>)", name, layer,
                          quad);
        };
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}{}", quadNode("Behind", 0),
                                            Format(R"(<node name="Hero" layer="1"><components>{}<component type="SkeletonComponent" {}/></components></node>)", kSlideTransform, SlideAttributes()),
                                            quadNode("Front", 2))));
        Step();

        const Vector<DrawCall>& calls = Draw();

        ASSERT_EQ(calls.size(), 3u);
        EXPECT_EQ(calls[0].kind, DrawKind::Rect);
        EXPECT_EQ(calls[1].kind, DrawKind::Geometry);
        EXPECT_EQ(calls[2].kind, DrawKind::Rect);
        EXPECT_EQ(calls[1].vertices.size(), 4u);
        EXPECT_EQ(calls[1].indices.size(), 6u);
        EXPECT_NE(calls[1].texture, nullptr);
    }

    TEST_F(SkeletonComponentTest, TheOriginIsTheBottomCentreOfTheBoxAndANodeWithoutASizeStandsOnItsPosition) {
        const String bare = R"(<node name="Bare"><components><component type="TransformComponent" x="30" y="40"/>)";
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/slider.skeleton.xml")", kMount).c_str())));

        Step();

        // No clip: the setup pose. The box is {10, 20, 100, 200}, so the origin is (60, 220)
        Vec2 corner = TopLeft();
        EXPECT_NEAR(corner.x, 55.0f, kTolerance);
        EXPECT_NEAR(corner.y, 200.0f, kTolerance);
        ASSERT_EQ(_renderer->calls.size(), 1u);
        ASSERT_EQ(_renderer->calls[0].vertices.size(), 4u);
        EXPECT_NEAR(_renderer->calls[0].vertices[2].x, 65.0f, kTolerance) << "the bottom right corner";
        EXPECT_NEAR(_renderer->calls[0].vertices[2].y, 220.0f, kTolerance);

        _manager.Reset();
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"({}<component type="SkeletonComponent" skeleton="{}/slider.skeleton.xml"/></components></node>)", bare, kMount)));
        Step();
        corner = TopLeft();
        EXPECT_NEAR(corner.x, 25.0f, kTolerance);
        EXPECT_NEAR(corner.y, 20.0f, kTolerance);
    }

    TEST_F(SkeletonComponentTest, AScaledAndATurnedNodeCarryTheSkeleton) {
        // The pivot of the rect is its top left corner, so the scale and the turn are about the point (10, 20)
        const char* const rect = R"(width="100" height="200" pivotX="0" pivotY="0")";
        const String attributes = Format(R"(skeleton="{}/slider.skeleton.xml")", kMount);
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Scaled", attributes.c_str(), R"(<component type="TransformComponent" x="10" y="20" scaleX="2" scaleY="2"/>)", rect)));

        Step();

        // The top left of the region is (45, 180) in box space: doubled and moved
        Vec2 corner = TopLeft();
        EXPECT_NEAR(corner.x, 100.0f, kTolerance);
        EXPECT_NEAR(corner.y, 380.0f, kTolerance);

        _manager.Reset();
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Turned", attributes.c_str(), kSlideTransform, rect)));
        Require(Node("Turned").FindTransform()).SetRotationDegrees(90.0f);
        Step();

        // A quarter turn clockwise takes the box vector (x, y) to (-y, x): (45, 180) goes to (-180, 45)
        corner = TopLeft();
        EXPECT_NEAR(corner.x, -170.0f, kTolerance);
        EXPECT_NEAR(corner.y, 65.0f, kTolerance);
        ASSERT_EQ(_renderer->calls[0].vertices.size(), 4u);
        EXPECT_NEAR(_renderer->calls[0].vertices[1].x, -170.0f, kTolerance);
        EXPECT_NEAR(_renderer->calls[0].vertices[1].y, 75.0f, kTolerance);
    }

    TEST_F(SkeletonComponentTest, AMirroredNodeDrawsTheSameTriangles) {
        const String attributes = Format(R"(skeleton="{}/slider.skeleton.xml")", kMount);
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Mirrored", attributes.c_str(), R"(<component type="TransformComponent" x="10" y="20" scaleX="-1"/>)")));
        Step();

        const Vector<const DrawCall*> geometry = GeometryOf(Draw());

        ASSERT_EQ(geometry.size(), 1u);
        EXPECT_EQ(geometry[0]->vertices.size(), 4u);
        EXPECT_EQ(geometry[0]->indices.size(), 6u);
        for (const GeometryVertex& vertex : geometry[0]->vertices) {
            EXPECT_TRUE(std::isfinite(vertex.x) && std::isfinite(vertex.y));
        }
    }

    TEST_F(SkeletonComponentTest, TenComponentsOfOneSkeletonShareOneSpriteSetUntilTheLastLeaves) {
        String nodes;
        for (uint32_t i = 0; i < kTenHeroes; ++i) {
            nodes += Hero(Format("Hero{}", i).c_str(), SlideAttributes().c_str());
        }
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        Step();

        EXPECT_EQ(GeometryOf(Draw()).size(), kTenHeroes);
        EXPECT_EQ(SetCount(), 1u);
        EXPECT_EQ(BindCountOf("Hero0"), 1u);

        for (uint32_t i = 0; i < kTenHeroes; ++i) {
            EXPECT_EQ(SetCount(), 1u) << i;
            GetScene().GetRootNode().RemoveChild(&Node(Format("Hero{}", i)));
        }
        EXPECT_EQ(SetCount(), 0u);
    }

    TEST_F(SkeletonComponentTest, ALibraryChangeRebindsOnceInTheNextUpdateAndASpriteThatWasMissingDraws) {
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/late.skeleton.xml")", kMount).c_str())));
        Step();
        EXPECT_TRUE(GeometryOf(Draw()).empty()) << "the sprite is not in the library";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {kLate}), 1u);
        const uint32_t binds = BindCountOf("Hero");

        AddSprite(kLate, kAtlas);
        EXPECT_TRUE(GeometryOf(Draw()).empty()) << "the rebind is in the update";
        Step();
        EXPECT_EQ(GeometryOf(Draw()).size(), 1u);
        EXPECT_EQ(BindCountOf("Hero"), binds + 1);
        Step(3);
        EXPECT_EQ(BindCountOf("Hero"), binds + 1) << "a library that did not change binds nothing";
    }

    TEST_F(SkeletonComponentTest, ASkinSwapsTheAttachmentThatIsDrawn) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/arm.skeleton.xml")", kMount).c_str())));
        Step();

        // Plate and arm are alpha on the atlas, the hand is additive: two runs
        EXPECT_EQ(GeometryOf(Draw()).size(), 2u);

        SkeletonComponent& hero = Skeleton("Hero");
        hero._skins = {"gold"_intern};
        hero.OnPropertyWritten("skins");
        Step();

        // The gold arm is on the other picture: it splits the alpha run
        Vector<const DrawCall*> geometry = GeometryOf(Draw());
        ASSERT_EQ(geometry.size(), 3u);
        EXPECT_NE(geometry[0]->texture, geometry[1]->texture);
        EXPECT_EQ(geometry[0]->texture, geometry[2]->texture);

        hero._skins.clear();
        hero.OnPropertyWritten("skins");
        Step();
        EXPECT_EQ(GeometryOf(Draw()).size(), 2u);
    }

    TEST_F(SkeletonComponentTest, TheCleanUpOfTheRendererReleasesTheSpritesAndTheComponentsDrawNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", SlideAttributes().c_str())));
        Step();
        ASSERT_EQ(GeometryOf(Draw()).size(), 1u);
        const uint32_t waited = _renderer->waitIdleCalls;

        ApplicationEvents::ApplicationCleanUpEvent::Emit();

        EXPECT_GT(_renderer->waitIdleCalls, waited);
        EXPECT_TRUE(GeometryOf(Draw()).empty());
        AddSprite(kBody, kAtlas);
        Step(2);
        EXPECT_TRUE(GeometryOf(Draw()).empty()) << "nothing is bound again once the renderer is gone";
    }

    TEST_F(SkeletonComponentTest, ASkeletonWrittenLaterIsLoadedThen) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", "")));
        Step();
        EXPECT_TRUE(GeometryOf(Draw()).empty());

        SkeletonComponent& hero = Skeleton("Hero");
        hero._skeleton = PoolString::Intern(Format("{}/slider.skeleton.xml", kMount));
        hero._clip = "slide"_intern;
        hero.OnPropertyWritten("skeleton");
        Step();

        EXPECT_NEAR(TopLeft().x, 65.0f, kTolerance);
    }

    TEST_F(SkeletonComponentTest, AMissingFileIsOneErrorAndNothingIsDrawn) {
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/missing.skeleton.xml" clip="slide")", kMount).c_str())));

        Step(3);

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"missing.skeleton.xml"}), 1u);
        EXPECT_TRUE(GeometryOf(Draw()).empty());
    }

    TEST_F(SkeletonComponentTest, ANodeWithoutATransformIsOneWarningAndNothingIsDrawn) {
        LogRecorder log;
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Bare"><components><component type="SkeletonComponent" {}/></components></node>)", SlideAttributes())));

        Step(3);

        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"no TransformComponent"}), 1u);
        EXPECT_TRUE(GeometryOf(Draw()).empty());
    }

    TEST_F(SkeletonComponentTest, ADisabledComponentUpdatesAndDrawsNothing) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"({} enabled="false")", SlideAttributes()).c_str())));
        Step(2);

        EXPECT_TRUE(GeometryOf(Draw()).empty());
        EXPECT_TRUE(Skeleton("Hero")._state.empty());

        Skeleton("Hero").SetEnabled(true);
        Step();
        EXPECT_NEAR(TopLeft().x, 65.0f, kTolerance);
    }

    TEST_F(SkeletonComponentTest, ALoopAsksForFramesAndAOneShotStopsAskingWhenItEnds) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"({} loop="false")", SlideAttributes()).c_str())));
        FrameDemand& demand = CoreManager::GetFrameDemand();
        demand.Configure({.mode = FramePacingMode::OnDemand});
        const auto framesAsked = [&] {
            const FrameDemand::Clock::time_point now{std::chrono::hours(1)};
            for (int i = 0; i <= FrameDemand::kSettleFrames; ++i) {
                demand.BeginFrame(now);
                CoreManager::GetTime().Advance(0.0625);
                _manager->UpdateAll();
                demand.EndFrame();
            }
            return demand.Plan(now, {}).kind;
        };

        EXPECT_EQ(framesAsked(), FramePlanKind::Frame);
        Step(4);
        EXPECT_TRUE(Skeleton("Hero")._state[0].finished);
        EXPECT_EQ(framesAsked(), FramePlanKind::Sleep);

        Skeleton("Hero")._loop = true;
        Skeleton("Hero").OnPropertyWritten("loop");
        EXPECT_EQ(framesAsked(), FramePlanKind::Frame);
    }

    TEST_F(SkeletonComponentTest, ASteadyFrameOfTenSkeletonsAllocatesNothing) {
        String nodes;
        for (uint32_t i = 0; i < kTenHeroes; ++i) {
            nodes += Hero(Format("Hero{}", i).c_str(), SlideAttributes().c_str());
        }
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        const auto frame = [&] {
            Step();
            _manager->DrawAll();
        };
        // Two turns of the clip, so every key has been passed and the recorder has the storage of an equal frame
        for (int i = 0; i < 8; ++i) {
            _renderer->ClearCalls();
            frame();
        }
        _renderer->ClearCalls();

        ExpectNoAllocations(frame);
    }

}  // namespace BECore::Tests
