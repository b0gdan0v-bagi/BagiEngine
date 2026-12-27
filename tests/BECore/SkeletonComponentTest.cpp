#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/BindingsComponentTest.h>
#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Renderer/RendererManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/Components/SkeletonSpriteSystem.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/SkeletonTest/SkeletonTestData.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/EvictProbe.h>
#include <Common/LogRecorder.h>
#include <Common/MountedFolderTest.h>
#include <Common/Printers.h>
#include <Common/RecordingRenderer.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ApplicationEvents.h>
#include <Events/EventsByName.h>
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
            // `hold` keeps the root 100 along +X; `ping` moves nothing and has two events at 0.25 s
            SkeletonBoneTimeline hold;
            hold.bone = 0;
            hold.translate = {MakeKey(0.0f, 100.0f), MakeKey(1.0f, 100.0f)};
            data.clips.resize(3);
            data.clips[0].name = "slide"_intern;
            data.clips[0].duration = 1.0f;
            data.clips[0].boneTimelines = {slide};
            data.clips[1].name = "hold"_intern;
            data.clips[1].duration = 1.0f;
            data.clips[1].boneTimelines = {hold};
            data.clips[2].name = "ping"_intern;
            data.clips[2].duration = 1.0f;
            data.clips[2].events.resize(2);
            data.clips[2].events[0].name = "first"_intern;
            data.clips[2].events[0].time = 0.25f;
            data.clips[2].events[1].name = "second"_intern;
            data.clips[2].events[1].time = 0.25f;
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

        SkeletonLayer NamedLayer() {
            SkeletonLayer layer;
            layer.name = "a"_intern;
            return layer;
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

        struct Received {
            SceneNode* node = nullptr;
            PoolString event;
            PoolString clip;
            PoolString track;
            int32_t intValue = 0;
            float floatValue = 0.0f;
            String stringValue;
        };

        class FiredRecorder : public SubscriptionHolder {
        public:
            FiredRecorder() {
                Subscribe<SkeletonEvents::SkeletonClipEventFired, &FiredRecorder::OnFired>(this);
            }

            [[nodiscard]] size_t Count(PoolString event) const {
                size_t count = 0;
                for (const Received& received : events) {
                    count += received.event == event ? 1 : 0;
                }
                return count;
            }

            Vector<Received> events;
            MoveOnlyFunction<void(const SkeletonEvents::SkeletonClipEventFired&)> then;

        private:
            void OnFired(const SkeletonEvents::SkeletonClipEventFired& e) {
                events.push_back({e.node, e.event, e.clip, e.track, e.intValue, e.floatValue, e.stringValue});
                if (then) {
                    then(e);
                }
            }
        };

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
            EngineEnvironment::UseSceneManager({});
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

    TEST_F(SkeletonComponentTest, ASkeletonThatStandsStillIsSkinnedAgainOnlyWhenSomethingMoved) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"({} loop="false")", SlideAttributes()).c_str())));
        SkeletonComponent& hero = Skeleton("Hero");
        // Long past the end of the clip
        Step(20);
        Draw();
        const uint32_t built = hero.GetBuildCount();
        Step(2);
        ASSERT_EQ(GeometryOf(Draw()).size(), 1u) << "what stands still is still drawn";
        EXPECT_EQ(hero.GetBuildCount(), built);

        const float left = TopLeft().x;
        Require(Node("Hero").GetComponent<TransformComponent>().Get()).SetPosition2D({100.0f, 20.0f});
        EXPECT_NE(TopLeft().x, left);
        EXPECT_EQ(hero.GetBuildCount(), built + 1) << "a move";

        AddSprite(kBody, kAtlas);
        Step();
        Draw();
        EXPECT_EQ(hero.GetBuildCount(), built + 2) << "a rebind";

        hero.OnPropertyWritten("skins");
        Draw();
        EXPECT_EQ(hero.GetBuildCount(), built + 3) << "the skins set again";

        ASSERT_TRUE(hero.Play("slide"_intern, {.loop = false, .restart = true}));
        Step();
        Draw();
        EXPECT_EQ(hero.GetBuildCount(), built + 4) << "a new play";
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

    TEST_F(SkeletonComponentTest, AWriteOfAFileThatDoesNotLoadLeavesNoState) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", SlideAttributes().c_str())));
        Step();
        SkeletonComponent& hero = Skeleton("Hero");
        ASSERT_EQ(hero._state.size(), 1u);

        hero._skeleton = PoolString::Intern(Format("{}/missing.skeleton.xml", kMount));
        hero.OnPropertyWritten("skeleton");
        Step();

        EXPECT_TRUE(hero._state.empty());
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

    TEST_F(SkeletonComponentTest, EventsAreSentOncePerLoopWithTheClipTheTrackAndTheValuesOfTheFile) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/arm.skeleton.xml" clip="wave")", kMount).c_str())));
        FiredRecorder recorder;
        // A script or a client of the control API has the name of the event only
        EventSubscriptions byName;
        size_t heardByName = 0;
        ASSERT_TRUE(byName.Subscribe("SkeletonClipEventFired", [&heardByName](const EventView&) { ++heardByName; }));

        Step(8);

        // The one-second loop passed its end twice: `land` at 1.0 comes at the end of each loop
        EXPECT_EQ(recorder.Count("step"_intern), 2u);
        EXPECT_EQ(recorder.Count("land"_intern), 2u);
        EXPECT_EQ(heardByName, 4u);
        ASSERT_FALSE(recorder.events.empty());
        const Received& first = recorder.events[0];
        EXPECT_EQ(first.event, "step"_intern);
        EXPECT_EQ(first.clip, "wave"_intern);
        EXPECT_TRUE(first.track.Empty());
        EXPECT_EQ(first.node, &Node("Hero"));
        EXPECT_EQ(first.intValue, 7);
        EXPECT_FLOAT_EQ(first.floatValue, 1.5f);
        EXPECT_EQ(first.stringValue, "left");
    }

    TEST_F(SkeletonComponentTest, AOneShotSendsItsEventsOnceAndSetTimeSendsNone) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/arm.skeleton.xml" clip="wave" loop="false")", kMount).c_str())));
        FiredRecorder recorder;

        Step(8);
        EXPECT_EQ(recorder.Count("step"_intern), 1u);
        EXPECT_EQ(recorder.Count("land"_intern), 1u);

        SkeletonComponent& hero = Skeleton("Hero");
        ASSERT_TRUE(hero.Play("wave"_intern, {.loop = true, .restart = true}));
        Step();
        ASSERT_EQ(recorder.Count("step"_intern), 2u);
        ASSERT_TRUE(hero.SetTime(0.0f));
        EXPECT_EQ(recorder.events.size(), 3u) << "a seek reports nothing";
        EXPECT_FLOAT_EQ(hero.GetTime(), 0.0f);
        Step();
        EXPECT_EQ(recorder.Count("step"_intern), 3u) << "the clip plays past it again";
    }

    TEST_F(SkeletonComponentTest, ALayersEventsCarryItsNameAndTheBasesTrackIsEmpty) {
        const String attributes = Format(R"(skeleton="{}/arm.skeleton.xml" clip="idle"><layers><item name="upper" clip="wave"/></layers>)", kMount);
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Hero"><components>{}<component type="SkeletonComponent" {}</component></components></node>)", kSlideTransform, attributes)));
        FiredRecorder recorder;

        Step();

        ASSERT_EQ(recorder.events.size(), 1u);
        EXPECT_EQ(recorder.events[0].event, "step"_intern);
        EXPECT_EQ(recorder.events[0].track, "upper"_intern);
        ASSERT_EQ(Skeleton("Hero")._state.size(), 2u);
        EXPECT_EQ(Skeleton("Hero")._state[1].track, "upper"_intern);
        EXPECT_EQ(Skeleton("Hero")._state[1].clip, "wave"_intern);
        EXPECT_EQ(Skeleton("Hero")._state[0].clip, "idle"_intern);
    }

    TEST_F(SkeletonComponentTest, PlayAndStopWriteTheFieldsAndRefuseWhatTheSkeletonLacks) {
        const String attributes = Format(R"(skeleton="{}/arm.skeleton.xml" clip="idle"><layers><item name="upper" clip="wave"/></layers>)", kMount);
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Hero"><components>{}<component type="SkeletonComponent" {}</component></components></node>)", kSlideTransform, attributes)));
        Step();
        SkeletonComponent& hero = Skeleton("Hero");

        ASSERT_TRUE(hero.Play("wave"_intern, {.loop = false, .speed = 2.0f}));
        EXPECT_EQ(hero._clip, "wave"_intern);
        EXPECT_FALSE(hero._loop);
        EXPECT_FLOAT_EQ(hero._speed, 2.0f);

        EXPECT_FALSE(hero.Play("NoClip"_intern));
        EXPECT_EQ(hero._clip, "wave"_intern) << "a refused call changes nothing";
        EXPECT_FALSE(hero.Play("idle"_intern, {}, "NoLayer"_intern));
        EXPECT_FALSE(hero.Stop("NoLayer"_intern));

        ASSERT_TRUE(hero.Play("idle"_intern, {.loop = false, .speed = 0.5f}, "upper"_intern));
        EXPECT_EQ(hero._layers[0].clip, "idle"_intern);
        EXPECT_FALSE(hero._layers[0].loop);
        EXPECT_FLOAT_EQ(hero._layers[0].speed, 0.5f);
        Step();
        EXPECT_EQ(hero._state[1].clip, "idle"_intern);

        ASSERT_TRUE(hero.Stop("upper"_intern));
        EXPECT_TRUE(hero._layers[0].clip.Empty());
        ASSERT_TRUE(hero.Stop());
        EXPECT_TRUE(hero._clip.Empty());

        EXPECT_FALSE(hero.SetLayerWeight(PoolString{}, 0.5f)) << "the base has no weight";
        ASSERT_TRUE(hero.SetLayerWeight("upper"_intern, 3.0f));
        EXPECT_FLOAT_EQ(hero._layers[0].weight, 1.0f);
        ASSERT_TRUE(hero.SetLayerWeight("upper"_intern, -1.0f));
        EXPECT_FLOAT_EQ(hero._layers[0].weight, 0.0f);
        EXPECT_FALSE(hero.SetTime(0.5f, "upper"_intern)) << "nothing plays there";
    }

    TEST_F(SkeletonComponentTest, ALayerAddedByCodeMakesThePlayerAgainAndPlaysOnIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/arm.skeleton.xml" clip="idle")", kMount).c_str())));
        Step();
        SkeletonComponent& hero = Skeleton("Hero");
        ASSERT_EQ(hero._state.size(), 1u);
        SkeletonLayer extra;
        extra.name = "extra"_intern;
        hero._layers.push_back(extra);

        ASSERT_TRUE(hero.Play("wave"_intern, {}, "extra"_intern));
        Step();

        ASSERT_EQ(hero._state.size(), 2u);
        EXPECT_EQ(hero._state[1].clip, "wave"_intern);
        EXPECT_FALSE(hero.IsFinished("extra"_intern));
        EXPECT_FLOAT_EQ(hero.GetTime("extra"_intern), kStep);
    }

    TEST_F(SkeletonComponentTest, AnUnknownClipLayerSkinOrBoneIsOneErrorEachNotOnePerFrame) {
        LogRecorder log;
        const String attributes = Format(R"(skeleton="{}/arm.skeleton.xml" clip="NoClip"><skins><item value="NoSkin"/></skins>
            <layers><item name="upper" clip="wave"><bones><item value="NoBone"/></bones></item></layers>)",
                                         kMount);
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Hero"><components>{}<component type="SkeletonComponent" {}</component></components></node>)", kSlideTransform, attributes)));
        SkeletonComponent& hero = Skeleton("Hero");

        Step(3);
        EXPECT_FALSE(hero.Play("NoClip2"_intern));
        EXPECT_FALSE(hero.Play("NoClip2"_intern));
        EXPECT_FALSE(hero.Stop("NoLayer"_intern));
        EXPECT_FALSE(hero.Stop("NoLayer"_intern));
        Step(3);

        LogEvent::Flush();
        for (const char* name : {"NoClip", "NoClip2", "NoSkin", "NoBone", "NoLayer"}) {
            EXPECT_EQ(log.Count(LogLevel::Error, {Format("named '{}'", name).c_str()}), 1u) << name;
        }
    }

    TEST_F(SkeletonComponentTest, ACallCrossFadesTheTrackFromWhatItShowed) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", SlideAttributes().c_str())));
        Step();
        ASSERT_TRUE(Skeleton("Hero").Play("hold"_intern, {.fade = 0.5f}));

        Step();

        // Half the fade: `slide` is at 0.5 s (20 along +X) and `hold` at 100, so 60; the origin is at 60 and the region's left edge 5 before the root
        EXPECT_NEAR(TopLeft().x, 115.0f, kTolerance);
    }

    TEST_F(SkeletonComponentTest, ALayerWithABoneMaskMovesOnlyItsBones) {
        const String arm = Format(R"(skeleton="{}/arm.skeleton.xml" clip="idle")", kMount);
        const String masked = Format(R"({}><layers><item name="upper" clip="wave"><bones><item value="hand"/></bones></item></layers>)", arm);
        ASSERT_NO_FATAL_FAILURE(Load(Format(R"(<node name="Plain"><components>{}<component type="SkeletonComponent" {}/></components></node>
            <node name="Masked"><components>{}<component type="SkeletonComponent" {}</component></components></node>)",
                                            kSlideTransform, arm, kSlideTransform, masked)));
        Step();

        const Vector<const DrawCall*> geometry = GeometryOf(Draw());

        // Each draws the plate and the arm on the atlas, then the additive hand: the shoulder and the elbow are the same, the hand is not
        ASSERT_EQ(geometry.size(), 4u);
        ASSERT_EQ(geometry[0]->vertices.size(), geometry[2]->vertices.size());
        for (size_t i = 0; i < geometry[0]->vertices.size(); ++i) {
            EXPECT_EQ(geometry[0]->vertices[i].x, geometry[2]->vertices[i].x) << i;
            EXPECT_EQ(geometry[0]->vertices[i].y, geometry[2]->vertices[i].y) << i;
        }
        ASSERT_EQ(geometry[1]->vertices.size(), geometry[3]->vertices.size());
        bool isHandMoved = false;
        for (size_t i = 0; i < geometry[1]->vertices.size(); ++i) {
            isHandMoved = isHandMoved || geometry[1]->vertices[i].x != geometry[3]->vertices[i].x || geometry[1]->vertices[i].y != geometry[3]->vertices[i].y;
        }
        EXPECT_TRUE(isHandMoved);
    }

    TEST_F(SkeletonComponentTest, AHandlerThatRemovesTheComponentStopsTheRestOfTheStep) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"(skeleton="{}/slider.skeleton.xml" clip="ping")", kMount).c_str())));
        FiredRecorder recorder;
        recorder.then = [this](const SkeletonEvents::SkeletonClipEventFired& e) {
            if (e.event == "first"_intern) {
                SceneNode& node = *e.node;
                node.GetParent()->RemoveChild(&node);
            }
        };

        Step();

        ASSERT_EQ(recorder.events.size(), 1u);
        EXPECT_EQ(recorder.events[0].event, "first"_intern);
    }

    TEST_F(SkeletonComponentTest, ABindingsDocumentReactsToTheEventWithItsPayload) {
        const String logic = R"(<node name="Logic"><components><component type="BndSpyComponent"/><component type="BindingsComponent"/></components></node>)";
        ASSERT_NO_FATAL_FAILURE(Load(Format("{}{}", logic, Hero("Hero", Format(R"(skeleton="{}/arm.skeleton.xml" clip="wave")", kMount).c_str()))));
        _manager->SetActiveScene("Stage"_intern);
        EngineEnvironment::UseSceneManager(_manager);
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(R"(<Bindings><context spy="BndSpyComponent"/><bindings>
            <binding on="SkeletonClipEventFired" when="event.event == 'step' &amp;&amp; event.intValue == 7" call="spy.Note" args="event.clip"/>
            <binding on="SkeletonClipEventFired" when="event.intValue == 5" call="spy.Note" args="event.event"/>
        </bindings></Bindings>)"));
        const auto linked = ReadBindings(reader, "skeleton.xml");
        ASSERT_TRUE(linked.has_value());
        BindingsComponent& bindings = Require(Node("Logic").GetComponent<BindingsComponent>().Get());
        bindings.Use(*linked);

        Step(5);

        const BindingsData::BndSpyComponent& spy = Require(Node("Logic").GetComponent<BindingsData::BndSpyComponent>().Get());
        EXPECT_FALSE(spy.notes.empty());
        for (const PoolString note : spy.notes) {
            EXPECT_EQ(note, "wave"_intern) << "only `step` carries 7, and no event carries 5";
        }
    }

    TEST_F(SkeletonComponentTest, ASteadyFrameOfTenSkeletonsAllocatesNothing) {
        String nodes;
        for (uint32_t i = 0; i < kTenHeroes - 1; ++i) {
            nodes += Hero(Format("Hero{}", i).c_str(), SlideAttributes().c_str());
        }
        // The tenth sends an event of the clip with a short text at every fourth frame, the measured one among them
        const String arm = Format(R"(skeleton="{}/arm.skeleton.xml" clip="idle"><layers><item name="upper" clip="wave"/></layers>)", kMount);
        nodes += Format(R"(<node name="Waving"><components>{}<component type="SkeletonComponent" {}</component></components></node>)", kSlideTransform, arm);
        ASSERT_NO_FATAL_FAILURE(Load(nodes));
        // Counts and keeps nothing, so the measure is the component's own
        struct Counter : SubscriptionHolder {
            Counter() {
                Subscribe<SkeletonEvents::SkeletonClipEventFired, &Counter::OnFired>(this);
            }
            void OnFired(const SkeletonEvents::SkeletonClipEventFired&) {
                ++count;
            }
            size_t count = 0;
        } counter;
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

        const size_t heard = counter.count;
        ExpectNoAllocations(frame);
        EXPECT_GT(counter.count, heard) << "the measured frame sent an event";
    }

    TEST_F(SkeletonComponentTest, TheControlApiReadsWhatPlaysAndRefusesAWriteOfIt) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", Format(R"({} loop="false")", SlideAttributes()).c_str())));
        ControlService service;
        SceneEditHistory history;
        RegisterSceneControl(service, [this] { return &GetScene(); }, {}, &history);
        const auto get = [&](StringView path) { return CallControlText(service, 1, "scene_get", Format(R"({{"node":"Hero","component":"SkeletonComponent","path":"{}"}})", path)); };
        Step();

        const ControlReply first = get("state[0].time");
        Step();
        const ControlReply second = get("state[0].time");
        Step(3);
        const ControlReply endedClip = get("state[0].clip");
        const ControlReply endedFlag = get("state[0].finished");

        ASSERT_TRUE(first.IsOk()) << first.ErrorMessage().c_str();
        EXPECT_EQ(NumberOf(first.Result(), "value"), 0.25);
        EXPECT_EQ(NumberOf(second.Result(), "value"), 0.5);
        EXPECT_EQ(StringOf(endedClip.Result(), "value"), "slide");
        EXPECT_EQ(BoolOf(endedFlag.Result(), "value"), true);
        const ControlReply written = CallControlText(service, 1, "scene_set", R"({"node":"Hero","component":"SkeletonComponent","path":"state[0].time","value":9})");
        EXPECT_EQ(written.ErrorCode(), "read_only");
        EXPECT_FLOAT_EQ(Skeleton("Hero")._state[0].time, 1.0f);
    }

    TEST_F(SkeletonComponentTest, WhatPlaysIsNeitherSavedNorCopiedByADuplicate) {
        ASSERT_NO_FATAL_FAILURE(Load(Hero("Hero", SlideAttributes().c_str())));
        Step(2);
        ASSERT_FALSE(Skeleton("Hero")._state.empty());

        pugi::xml_document document;
        pugi::xml_node nodes = document.append_child("nodes");
        AppendNodeElement(nodes, Node("Hero"));
        const String saved = XmlText(nodes);
        const IntrusivePtr<SceneNode> copy = GetScene().DuplicateNode(Node("Hero"));

        EXPECT_NE(saved.find("SkeletonComponent"), String::npos) << saved.c_str();
        EXPECT_NE(saved.find("slide"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("state"), String::npos) << saved.c_str();
        ASSERT_TRUE(copy);
        const auto component = copy->GetComponent<SkeletonComponent>();
        ASSERT_TRUE(component);
        EXPECT_TRUE(component->_state.empty());
        EXPECT_EQ(component->_clip, "slide"_intern);
    }

    TEST_F(SkeletonComponentTest, ContentChecksNameWhatThatCannotPlayWithoutLoadingTheFile) {
        const auto problemsOf = [](SkeletonComponent& component, const SceneNode& node) {
            ComponentProblems problems;
            component.ReportProblems(node, problems);
            return problems;
        };
        const auto withTransform = New<SceneNode>();
        withTransform->AddComponent(New<TransformComponent>());
        const auto bare = New<SceneNode>();
        SkeletonComponent plain;
        EXPECT_TRUE(problemsOf(plain, *withTransform).GetAll().empty()) << "an unconfigured component is no problem";
        const ComponentProblems noTransform = problemsOf(plain, *bare);
        ASSERT_EQ(noTransform.GetAll().size(), 1u);
        EXPECT_TRUE(noTransform.GetAll()[0].field.empty());

        struct Case {
            const char* what;
            const char* field;
            void (*make)(SkeletonComponent&);
        };
        const Case cases[] = {
            {"an empty skin", "skins", [](SkeletonComponent& c) { c._skins = {""_intern}; }},
            {"a negative speed", "speed", [](SkeletonComponent& c) { c._speed = -1.0f; }},
            {"a speed that is not a number", "speed", [](SkeletonComponent& c) { c._speed = std::nanf(""); }},
            {"a negative fade", "fade", [](SkeletonComponent& c) { c._fade = -0.1f; }},
            {"a layer without a name", "layers", [](SkeletonComponent& c) { c._layers.resize(1); }},
            {"two layers of a name", "layers", [](SkeletonComponent& c) { c._layers = {NamedLayer(), NamedLayer()}; }},
            {"a negative weight", "layers",
             [](SkeletonComponent& c) {
                 c._layers = {NamedLayer()};
                 c._layers[0].weight = -1.0f;
             }},
            {"a weight that is not a number", "layers",
             [](SkeletonComponent& c) {
                 c._layers = {NamedLayer()};
                 c._layers[0].weight = std::nanf("");
             }},
            {"a layer speed that is infinite", "layers",
             [](SkeletonComponent& c) {
                 c._layers = {NamedLayer()};
                 c._layers[0].speed = INFINITY;
             }},
            {"an empty bone", "layers",
             [](SkeletonComponent& c) {
                 c._layers = {NamedLayer()};
                 c._layers[0].bones = {""_intern};
             }},
        };
        for (const Case& item : cases) {
            SkeletonComponent component;
            item.make(component);

            const ComponentProblems problems = problemsOf(component, *withTransform);

            ASSERT_EQ(problems.GetAll().size(), 1u) << item.what;
            EXPECT_EQ(problems.GetAll()[0].field, item.field) << item.what;
            EXPECT_EQ(problems.GetAll()[0].severity, ContentSeverity::Error) << item.what;
        }
    }

    TEST_F(SkeletonComponentTest, ANodeFileWithTheComponentLoadsAndASaveKeepsWhatItSaid) {
        const Path folder = TestTempDirectory("BagiEngineSkeletonComponentTest");
        RemoveDirectory(folder);
        const String original = Format(R"(<node name="Hero" contentVersion="{}">
  <components>
    <component type="SkeletonComponent" skeleton="a/b.skeleton.xml" clip="idle" speed="2">
      <skins><item value="gold"/></skins>
      <layers>
        <item name="upper" clip="wave" weight="0.5"><bones><item value="arm"/></bones></item>
      </layers>
    </component>
  </components>
</node>
)",
                                       kContentVersion);
        WriteFile(folder / "root" / "config" / "nodes" / "Hero.xml", original);
        FileSystem files;
        files.AddContentRoot(folder / "root");
        files.Initialize();
        NodeFileDocument document(files, "nodes/Hero"_intern);
        ASSERT_TRUE(document.Refresh().has_value());

        const IntrusivePtr<SceneNode> view = document.MakeView();
        ASSERT_TRUE(view);
        const auto component = view->GetComponent<SkeletonComponent>();
        ASSERT_TRUE(component);
        EXPECT_EQ(component->_skeleton, "a/b.skeleton.xml"_intern);
        EXPECT_EQ(component->_skins, Vector<PoolString>{"gold"_intern});
        EXPECT_FLOAT_EQ(component->_speed, 2.0f);
        ASSERT_EQ(component->_layers.size(), 1u);
        EXPECT_EQ(component->_layers[0].bones, Vector<PoolString>{"arm"_intern});
        EXPECT_FLOAT_EQ(component->_layers[0].weight, 0.5f);

        ContentAddress address;
        address.path = "layers[0].weight";
        address.component = "SkeletonComponent";
        ASSERT_TRUE(document.Set(address, PropertyValue(std::in_place_type<double>, 0.75)).has_value());
        ASSERT_TRUE(document.Save().has_value());

        // The lists are written whole again: what the file said stays, the written leaf is the only change
        NodeFileDocument reloaded(files, "nodes/Hero"_intern);
        ASSERT_TRUE(reloaded.Refresh().has_value());
        const IntrusivePtr<SceneNode> again = reloaded.MakeView();
        ASSERT_TRUE(again);
        const auto kept = again->GetComponent<SkeletonComponent>();
        ASSERT_TRUE(kept);
        EXPECT_EQ(kept->_skeleton, component->_skeleton);
        EXPECT_EQ(kept->_skins, component->_skins);
        EXPECT_FLOAT_EQ(kept->_speed, 2.0f);
        ASSERT_EQ(kept->_layers.size(), 1u);
        EXPECT_EQ(kept->_layers[0].bones, component->_layers[0].bones);
        EXPECT_FLOAT_EQ(kept->_layers[0].weight, 0.75f);
        RemoveDirectory(folder);
    }

}  // namespace BECore::Tests
