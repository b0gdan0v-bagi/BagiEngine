// A shifted scene and what keeps or says its state: a Stop, a reload, a state dump, a save and the control API (BECore/Scene/Origin)

#include <BECore/Config/ConfigManager.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneStateSnapshot.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlFind.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    namespace {

        class SceneOriginStateTest : public ScriptSceneTest {
        protected:
            SceneOriginStateTest() : ScriptSceneTest("origin_state") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                CoreManager::GetSceneEditHistory().Clear();
            }

            void TearDown() override {
                _session.Reset();
                CoreManager::GetSceneEditHistory().Clear();
                EngineEnvironment::UseSceneManager({});
                ScriptSceneTest::TearDown();
            }

            /// A focus at @p focusX that asks for a shift past 100 units, and a box at X 3
            void LoadAt(float focusX) {
                Load(Format(R"(<node name="Focus"><components><component type="TransformComponent" x="{}"/><component type="OriginShiftComponent" shiftDistance="100"/></components></node>)"
                            R"(<node name="Box"><components><component type="TransformComponent" x="3"/></components></node>)",
                            focusX));
                EngineEnvironment::UseSceneManager(_manager);
            }

            Scene& Main() {
                return Require(Root().TryGetScene());
            }

            TransformComponent& Transform(StringView node) {
                return Require(Node(node).GetComponent<TransformComponent>());
            }

            float XOf(StringView node) {
                return Transform(node).GetPosition().x;
            }

            double PlaceXOf(StringView node) {
                return Main().ToPlace(Transform(node).GetPosition()).x;
            }

            /// Moves the focus to the scene position @p x and runs the frame that shifts the origin under it
            void GoTo(float x) {
                Transform("Focus").SetPosition({x, 0.0f, 0.0f});
                Frame();
            }

            String Dump() {
                const auto text = SerializeStateDump(CaptureStateDump("TestApp", *_manager));
                EXPECT_TRUE(text.has_value());
                return text.value_or(String{});
            }

            std::expected<Vector<StateDumpUnsaved>, StateDumpError> TryLoadDump(const String& text) {
                const auto dump = ParseStateDump({reinterpret_cast<const uint8_t*>(text.data()), text.size()}, "TestApp");
                if (!dump) {
                    return std::unexpected(dump.error());
                }
                return LoadStateDump(*dump, _session);
            }

            PlaySession _session;
        };

    }  // namespace

    TEST_F(SceneOriginStateTest, AStopAfterAShiftBringsTheOriginBackWithThePositions) {
        LoadAt(10.0f);
        _session.BeginEditing();
        _session.Play(true);
        GoTo(500.0f);
        ASSERT_NE(Main().GetOrigin(), Vec3d{});

        _session.Stop();

        EXPECT_EQ(Main().GetOrigin(), Vec3d{});
        EXPECT_EQ(XOf("Focus"), 10.0f);
        EXPECT_EQ(XOf("Box"), 3.0f);
    }

    TEST_F(SceneOriginStateTest, AStateTakenAfterAShiftComesBackWithItsOrigin) {
        LoadAt(500.0f);
        Frame();
        const Vec3d origin = Main().GetOrigin();
        ASSERT_NE(origin, Vec3d{});
        const SceneStateSnapshot runStart = SceneStateSnapshot::Capture(*_manager);
        GoTo(900.0f);
        ASSERT_NE(Main().GetOrigin(), origin);

        ASSERT_TRUE(runStart.Restore(*_manager));

        EXPECT_EQ(Main().GetOrigin(), origin);
        EXPECT_EQ(PlaceXOf("Focus"), 500.0);
        EXPECT_EQ(PlaceXOf("Box"), 3.0);
        Frame();
        EXPECT_EQ(Main().GetOrigin(), origin) << "the positions are those of that origin, so nothing is far";
    }

    TEST_F(SceneOriginStateTest, ASceneReadAnewTakesTheShiftedOneBackToItsFirstOrigin) {
        LoadAt(500.0f);
        IntrusivePtr<SceneManager> fresh = _manager;
        const SceneStateSnapshot read = SceneStateSnapshot::CaptureScene(*fresh, "Main"_intern);
        fresh.Reset();
        LoadAt(500.0f);
        Frame();
        ASSERT_NE(Main().GetOrigin(), Vec3d{});

        ASSERT_TRUE(read.RestoreByName(*_manager));

        EXPECT_EQ(Main().GetOrigin(), Vec3d{});
        EXPECT_EQ(XOf("Focus"), 500.0f);
        EXPECT_EQ(XOf("Box"), 3.0f);
    }

    TEST_F(SceneOriginStateTest, ADumpOfAShiftedSceneLoadsToTheSamePlaces) {
        LoadAt(500.0f);
        Frame();
        const Vec3d origin = Main().GetOrigin();
        ASSERT_NE(origin, Vec3d{});
        const String dumped = Dump();

        LoadAt(500.0f);
        const auto loaded = TryLoadDump(dumped);

        ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        EXPECT_EQ(Main().GetOrigin(), origin);
        EXPECT_EQ(PlaceXOf("Focus"), 500.0);
        EXPECT_EQ(PlaceXOf("Box"), 3.0);
    }

    TEST_F(SceneOriginStateTest, ADumpFromBeforeAShiftTakesTheOriginBack) {
        LoadAt(10.0f);
        const String dumped = Dump();
        EXPECT_FALSE(Has(dumped, "origin=")) << dumped.c_str();
        GoTo(500.0f);
        ASSERT_NE(Main().GetOrigin(), Vec3d{});

        const auto loaded = TryLoadDump(dumped);

        ASSERT_TRUE(loaded.has_value()) << loaded.error().detail.c_str();
        EXPECT_EQ(Main().GetOrigin(), Vec3d{});
        EXPECT_EQ(XOf("Focus"), 10.0f);
        EXPECT_EQ(XOf("Box"), 3.0f);
    }

    TEST_F(SceneOriginStateTest, ADumpWithABadOriginIsRefusedWithTheAppUntouched) {
        LoadAt(500.0f);
        Frame();
        const Vec3d origin = Main().GetOrigin();
        const String dumped = Dump();
        const String written = Format(R"(origin="{},0,0")", origin.x);
        const size_t at = dumped.find(written);
        ASSERT_NE(at, String::npos) << dumped.c_str();
        const float boxX = XOf("Box");
        const uint64_t box = Node("Box").GetRuntimeId();

        for (const char* const bad : {"", "1,2", "1,2,3,4", "1,two,3", "inf,0,0", "0,nan,0"}) {
            String text = dumped;
            text.replace(at, written.size(), Format(R"(origin="{}")", bad));
            const auto loaded = TryLoadDump(text);
            ASSERT_FALSE(loaded.has_value()) << bad;
            EXPECT_EQ(loaded.error().kind, StateDumpErrorKind::Invalid) << bad;
        }

        EXPECT_EQ(Main().GetOrigin(), origin);
        EXPECT_EQ(XOf("Box"), boxX);
        EXPECT_EQ(Node("Box").GetRuntimeId(), box);
    }

    TEST_F(SceneOriginStateTest, AShiftedSceneIsNotSaved) {
        const Path config = _dir / "save" / "config" / "SceneConfig.xml";
        constexpr StringView kFile = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes/></scene></scenes></SceneManager>)";
        WriteFile(config, kFile);
        FileSystem files;
        files.AddContentRoot(_dir / "save");
        files.Initialize();
        ConfigManager configs(files);
        configs.Initialize();
        LoadAt(500.0f);
        Frame();
        ASSERT_NE(Main().GetOrigin(), Vec3d{});

        const auto saved = SaveSceneToConfig(configs, Main());

        ASSERT_FALSE(saved.has_value());
        EXPECT_TRUE(Has(String(saved.error()), "origin")) << String(saved.error()).c_str();
        const String kept = ReadFile(config);
        EXPECT_TRUE(StringView(kept) == kFile) << kept.c_str();
    }

    TEST_F(SceneOriginStateTest, TheNodeListsSayTheOriginOfAShiftedScene) {
        LoadAt(10.0f);
        ControlService service;
        RegisterSceneControl(service, [this] { return &Main(); });
        RegisterSceneFindControl(service, [this] { return &Main(); });
        const auto call = [&service](StringView method) { return CallControlText(service, 1, method, method == "scene_find" ? R"({"name":"Box"})" : StringView{}); };

        for (const StringView method : {StringView("scene_tree"), StringView("scene_find")}) {
            const ControlReply before = call(method);
            ASSERT_TRUE(before.IsOk()) << String(before.Text()).c_str();
            EXPECT_EQ(RawOf(before.Result(), "origin"), "") << "no member for a scene nothing shifted";
        }

        GoTo(500.0f);
        for (const StringView method : {StringView("scene_tree"), StringView("scene_find")}) {
            const ControlReply after = call(method);
            const JsonView origin = MemberOf(after.Result(), "origin");
            EXPECT_EQ(NumberOf(origin, "x"), Main().GetOrigin().x) << String(after.Text()).c_str();
            EXPECT_EQ(NumberOf(origin, "y"), 0.0);
            EXPECT_EQ(NumberOf(origin, "z"), 0.0);
        }
    }

}  // namespace BECore::Tests
