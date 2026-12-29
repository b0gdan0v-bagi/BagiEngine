// `terrain_edit` and `terrain_paint` of the asset inspector widget, over a game folder of its own that the tiles of a scene read too.

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Terrain/TerrainComponent.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/AssetInspector/TerrainFilesControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr uint32_t kSide = 5;
        constexpr float kTolerance = 1e-3f;
        constexpr StringView kGround = "assets/terrain/ground.r16";
        constexpr StringView kTile = R"("tileSize":{"x":8,"y":8},"minHeight":0,"maxHeight":10)";
        constexpr StringView kUndo = R"({"path":"assets/terrain/ground.r16","undo":true})";
        constexpr StringView kWeights = "assets/terrain/weights.png";

        constexpr const char* kSceneXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Land"><nodes>
    <node name="Ground"><components>
      <component type="TransformComponent"/>
      <component type="TerrainComponent" heightMap="assets/terrain/ground.r16" minHeight="0" maxHeight="10"><size x="8" y="8"/></component>
    </components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        String Flat() {
            return String(size_t{kSide} * kSide * sizeof(uint16_t), '\0');
        }

        String Edit(StringView ops, StringView path = kGround) {
            return Format(R"({{"path":"{}",{},"ops":[{}]}})", path, kTile, ops);
        }

        String Level(float height) {
            return Edit(Format(R"({{"op":"level","height":{}}})", height));
        }

        String Paint(StringView rules, StringView extra = {}, StringView path = kWeights) {
            return Format(R"({{"path":"{}","heightMap":"{}",{},"resolution":4,"rules":[{}]{}{}}})", path, kGround, kTile, rules, extra.empty() ? "" : ",", extra);
        }

    }  // namespace

    class TerrainFilesControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = AbsoluteNormalPath(TestTempDirectory("terrainfilescontrol"));
            MakeEmptyDirectory(_dir);
            MakeDirectory(_dir / "engine" / "assets" / "terrain");
            MakeDirectory(_dir / "game" / "assets" / "terrain");
            MakeDirectory(_dir / "game" / "config");
            WriteFile(Ground(), Flat());
            _fileSystem.AddContentRoot(_dir / "engine");
            _fileSystem.AddContentRoot(_dir / "game");
            _fileSystem.Initialize();

            // The tiles of the scene load through the engine's file system
            FileSystem& engine = CoreManager::GetFileSystem();
            _engineLayers = engine.GetMountLayers(MountPoints::assets);
            ASSERT_TRUE(engine.Mount(MountPoints::assets, _dir / "game" / "assets"));

            RegisterControlBuiltins(_service);
            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetEviction([this](StringView path) { _evicted.push_back(String(path)); });
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            FileSystem& engine = CoreManager::GetFileSystem();
            engine.Unmount(MountPoints::assets);
            for (const Path& layer : _engineLayers) {
                engine.Mount(MountPoints::assets, layer);
            }
            RemoveDirectory(_dir);
        }

        void LoadScene() {
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString(kSceneXml));
            _manager = LoadTestScenes(deserializer);
            ASSERT_FALSE(deserializer.HasErrors());
            _manager->Initialize();
            EngineEnvironment::UseSceneManager(_manager);
        }

        float Height() const {
            const Scene& scene = *_manager->GetSceneByName("Land"_intern);
            return Require(FindTerrainHeight(scene, 0.0f, 0.0f));
        }

        Path Ground() const {
            return _dir / "game" / "assets/terrain/ground.r16";
        }

        ControlReply Call(StringView method, StringView params) {
            return CallControlText(_service, 1, method, params);
        }

        /// The code of the refusal, empty for an answer
        String Code(StringView method, StringView params) {
            return String(Call(method, params).ErrorCode());
        }

        Path _dir;
        FileSystem _fileSystem;
        Vector<Path> _engineLayers;
        Vector<String> _evicted;
        ControlService _service;
        IntrusivePtr<AssetInspectorWidget> _widget;
        IntrusivePtr<SceneManager> _manager;
    };

    TEST_F(TerrainFilesControlTest, AnEditShapesTheFileALoadedTileFollowsAndUndoGivesTheSameBytesBack) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());

        const ControlReply edited = Call("terrain_edit", Level(4.0f));

        ASSERT_TRUE(edited.IsOk()) << edited.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(edited.Result(), "path"), kGround);
        EXPECT_EQ(IntOf(edited.Result(), "side"), kSide);
        EXPECT_EQ(IntOf(edited.Result(), "clipped"), 0);
        EXPECT_NEAR(Require(MemberOf(edited.Result(), "lowest").AsDouble()), 4.0, kTolerance);
        EXPECT_NEAR(Require(MemberOf(edited.Result(), "highest").AsDouble()), 4.0, kTolerance);
        EXPECT_NEAR(Height(), 4.0f, kTolerance);

        const ControlReply raised = Call("terrain_edit", Edit(R"({"op":"hill","radius":3,"height":20})"));
        ASSERT_TRUE(raised.IsOk()) << raised.ErrorMessage().c_str();
        EXPECT_GT(Require(MemberOf(raised.Result(), "clipped").AsInt64()), 0);
        EXPECT_NEAR(Height(), 10.0f, kTolerance);

        ASSERT_TRUE(Call("terrain_edit", kUndo).IsOk());
        EXPECT_NEAR(Height(), 4.0f, kTolerance);
        const ControlReply undone = Call("terrain_edit", kUndo);
        ASSERT_TRUE(undone.IsOk()) << undone.ErrorMessage().c_str();
        EXPECT_NEAR(Require(MemberOf(undone.Result(), "highest").AsDouble()), 0.0, kTolerance);
        EXPECT_EQ(ReadFile(Ground()), Flat());
        EXPECT_NEAR(Height(), 0.0f, kTolerance);
        EXPECT_EQ(Code("terrain_edit", kUndo), "nothing_to_undo");
    }

    TEST_F(TerrainFilesControlTest, WhatAClientsCallWroteIsRecordedAsItsFileTouchAndNothingElse) {
        const IntrusivePtr<ControlClient> client = _service.OpenLocalClient("agent");
        const auto post = [&](StringView method, StringView params) {
            _service.Post(MakeRequestText(1, method, params), [](const String&) {}, client);
            _service.Drain();
        };
        const ControlFileTouches& touches = _service.FileTouches();

        post("terrain_edit", Edit(R"({"op":"dig"})"));
        EXPECT_EQ(touches.Size(), 0u);

        post("terrain_edit", Level(4.0f));
        ASSERT_EQ(touches.Size(), 1u);
        EXPECT_EQ(touches.At(0).path, kGround);
        EXPECT_EQ(touches.At(0).client.Get(), client.Get());
        EXPECT_TRUE(touches.At(0).pastUndo);

        const uint64_t version = touches.GetVersion();
        post("terrain_edit", Level(4.0f));
        EXPECT_EQ(touches.GetVersion(), version) << "an edit that changes no byte wrote nothing";
        post("terrain_edit", kUndo);
        EXPECT_NE(touches.GetVersion(), version);

        post("terrain_paint", Paint(R"({"layer":2,"where":"fill"})"));
        ASSERT_EQ(touches.Size(), 2u);
        EXPECT_EQ(touches.At(1).path, kWeights);
        EXPECT_EQ(touches.At(1).client.Get(), client.Get());
        EXPECT_TRUE(touches.At(1).pastUndo);
    }

    TEST_F(TerrainFilesControlTest, ATileThatNamedAHeightMapBeforeItWasMadeGetsItsGround) {
        RemoveFile(Ground());
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        const Scene& scene = *_manager->GetSceneByName("Land"_intern);
        ASSERT_FALSE(FindTerrainHeight(scene, 0.0f, 0.0f).has_value());

        const ControlReply made = Call("asset_make", Format(R"({{"kind":"heightmap","name":"ground","size":{}}})", kSide));

        ASSERT_TRUE(made.IsOk()) << made.ErrorMessage().c_str();
        EXPECT_NEAR(Height(), 0.0f, kTolerance);
    }

    TEST_F(TerrainFilesControlTest, ATileThatNamedAHeightMapBeforeItWasImportedGetsItsGround) {
        RemoveFile(Ground());
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        // Every sample at the top of the range: a height no flat map has
        const Path source = _dir / "ground.r16";
        WriteFile(source, String(size_t{kSide} * kSide * sizeof(uint16_t), '\xff'));

        const ControlReply imported = Call("asset_import", Format(R"({{"source":"{}"}})", source.View()));

        ASSERT_TRUE(imported.IsOk()) << imported.ErrorMessage().c_str();
        EXPECT_NEAR(Height(), 10.0f, kTolerance);
    }

    TEST_F(TerrainFilesControlTest, EveryRefusedEditLeavesTheFileAsItWas) {
        WriteFile(_dir / "game" / "assets/terrain/short.r16", "abc");
        const String level = R"({"op":"level","height":4})";
        String many = level;
        for (size_t i = 0; i < kMaxTerrainRequestShapes; ++i) {
            many += "," + level;
        }
        String road = R"({"op":"road","points":[{"x":0,"y":0,"z":0})";
        for (size_t i = 0; i < kMaxTerrainRequestRoadPoints; ++i) {
            road += R"(,{"x":1,"y":0,"z":0})";
        }
        road += "]}";

        const Vector<Pair<String, StringView>> refused = {
            {Format(R"({{"path":"{}","ops":[{}]}})", kGround, level), "invalid_params"},
            {Format(R"({{"path":"{}",{},"ops":[]}})", kGround, kTile), "invalid_params"},
            {Format(R"({{"path":"{}","tileSize":{{"x":8,"y":8}},"minHeight":1,"maxHeight":1,"ops":[{}]}})", kGround, level), "invalid_params"},
            {Edit(many), "invalid_params"},
            {Edit(road), "invalid_params"},
            // A later operation that is wrong: the ones before it are not applied
            {Edit(level + R"(,{"op":"dig"})"), "invalid_params"},
            {Edit(level + R"(,{"op":"hill","rdius":2})"), "invalid_params"},
            {Edit(level + R"(,{"op":"hill","radius":0})"), "invalid_params"},
            {Edit(level + R"(,{"op":"level","height":1e300})"), "invalid_params"},
            {Format(R"({{"path":"{}","undo":true,"ops":[{}]}})", kGround, level), "invalid_params"},
            {Edit(level, "assets/terrain/Ground.r16"), "asset_not_found"},
            {Edit(level, "assets/terrain/none.r16"), "asset_not_found"},
            {Edit(level, "assets/terrain/ground.png"), "invalid_params"},
            {Edit(level, "assets/terrain/short.r16"), "unsupported_asset"},
        };
        for (const auto& [params, code] : refused) {
            EXPECT_EQ(Code("terrain_edit", params), code) << params.c_str();
        }
        EXPECT_EQ(ReadFile(Ground()), Flat());
    }

    TEST_F(TerrainFilesControlTest, UndoRefusesAFileThatSomebodyElseWroteAndDoesNotReachBehindThatWrite) {
        ASSERT_TRUE(Call("terrain_edit", Level(4.0f)).IsOk());
        String other = Flat();
        other[0] = 'x';
        WriteFile(Ground(), other);

        EXPECT_EQ(Code("terrain_edit", kUndo), "file_changed");
        EXPECT_EQ(ReadFile(Ground()), other);

        ASSERT_TRUE(Call("terrain_edit", Level(6.0f)).IsOk());
        ASSERT_TRUE(Call("terrain_edit", kUndo).IsOk());
        EXPECT_EQ(ReadFile(Ground()), other);
        EXPECT_EQ(Code("terrain_edit", kUndo), "nothing_to_undo") << "the step before the other writer's change is gone";
    }

    TEST_F(TerrainFilesControlTest, OnlyTheLatestEditsAreHeldAndAnEditThatChangesNothingIsNone) {
        for (size_t i = 0; i <= TerrainFileEdits::kMaxUndoSteps; ++i) {
            ASSERT_TRUE(Call("terrain_edit", Level(0.5f * static_cast<float>(i + 1))).IsOk()) << i;
        }
        ASSERT_TRUE(Call("terrain_edit", Level(0.5f * static_cast<float>(TerrainFileEdits::kMaxUndoSteps + 1))).IsOk());

        for (size_t i = 0; i < TerrainFileEdits::kMaxUndoSteps; ++i) {
            ASSERT_TRUE(Call("terrain_edit", kUndo).IsOk()) << i;
        }
        EXPECT_EQ(Code("terrain_edit", kUndo), "nothing_to_undo");
        EXPECT_NE(ReadFile(Ground()), Flat()) << "the oldest edit was dropped";
    }

    TEST_F(TerrainFilesControlTest, AHeightMapOfALowerLayerIsEditedAsACopyOfTheTopOne) {
        const Path below = _dir / "engine" / "assets/terrain/shared.r16";
        WriteFile(below, Flat());

        const ControlReply edited = Call("terrain_edit", Edit(R"({"op":"level","height":4})", "assets/terrain/shared.r16"));

        ASSERT_TRUE(edited.IsOk()) << edited.ErrorMessage().c_str();
        EXPECT_EQ(ReadFile(below), Flat());
        EXPECT_NE(ReadFile(_dir / "game" / "assets/terrain/shared.r16"), Flat());
    }

    TEST_F(TerrainFilesControlTest, ALinkedHeightMapIsNotWrittenThrough) {
        const Path outside = _dir / "outside.r16";
        WriteFile(outside, Flat());
        CreateSymlink(_dir / "game" / "assets/terrain/link.r16", outside);

        EXPECT_EQ(Code("terrain_edit", Edit(R"({"op":"level","height":4})", "assets/terrain/link.r16")), "save_failed");

        EXPECT_EQ(ReadFile(outside), Flat());
        EXPECT_TRUE(IsSymbolicLink((_dir / "game" / "assets/terrain/link.r16").View()));
    }

    TEST_F(TerrainFilesControlTest, PaintingWritesAPictureAndReplacesOneOnlyWhenTold) {
        const Path picture = _dir / "game" / "assets/terrain/weights.png";
        const String rock = R"({"layer":2,"where":"fill"})";

        const ControlReply painted = Call("terrain_paint", Paint(rock));

        ASSERT_TRUE(painted.IsOk()) << painted.ErrorMessage().c_str();
        EXPECT_EQ(StringOf(painted.Result(), "path"), kWeights);
        EXPECT_EQ(IntOf(painted.Result(), "resolution"), 4);
        EXPECT_EQ(RawOf(painted.Result(), "shares"), "[0.0,0.0,1.0,0.0]");
        EXPECT_EQ(_evicted, (Vector<String>{String(kWeights)}));
        const String first = ReadFile(picture);

        const String sand = R"({"layer":3,"where":"fill"})";
        EXPECT_EQ(Code("terrain_paint", Paint(sand)), "asset_exists");
        EXPECT_EQ(ReadFile(picture), first);
        ASSERT_TRUE(Call("terrain_paint", Paint(sand, R"("replace":true)")).IsOk());
        EXPECT_NE(ReadFile(picture), first);
        EXPECT_EQ(_evicted.size(), 2u);
    }

    TEST_F(TerrainFilesControlTest, ANewWeightMapInAFolderOfAnotherCaseIsRefusedWithTheDisksSpelling) {
        const ControlReply painted = Call("terrain_paint", Paint(R"({"layer":2,"where":"fill"})", {}, "assets/Terrain/weights.png"));

        ASSERT_EQ(painted.ErrorCode(), "invalid_params");
        EXPECT_NE(String(painted.ErrorMessage()).find("'assets/terrain/weights.png'"), String::npos) << painted.ErrorMessage().c_str();
        EXPECT_FALSE(PathExists(_dir / "game" / "assets/terrain/weights.png"));
    }

    TEST_F(TerrainFilesControlTest, ARefusedPaintingMakesNoFile) {
        const String rock = R"({"layer":2,"where":"fill"})";
        const Vector<Pair<String, StringView>> refused = {
            {Paint(R"({"layer":4,"where":"fill"})"), "invalid_params"},
            {Paint(R"({"where":"fill"})"), "invalid_params"},
            {Paint(R"({"layer":1,"where":"wet"})"), "invalid_params"},
            {Paint(R"({"layer":1,"where":"slope","from":30,"to":30})"), "invalid_params"},
            {Paint(rock, {}, "assets/terrain/weights.jpg"), "invalid_params"},
            {Paint(rock, {}, "config/weights.png"), "invalid_params"},
            {Format(R"({{"path":"{}","heightMap":"assets/terrain/none.r16",{},"rules":[{}]}})", kWeights, kTile, rock), "asset_not_found"},
            {Format(R"({{"path":"{}","heightMap":"{}",{},"resolution":5,"rules":[{}]}})", kWeights, kGround, kTile, rock), "invalid_params"},
        };
        for (const auto& [params, code] : refused) {
            EXPECT_EQ(Code("terrain_paint", params), code) << params.c_str();
        }
        EXPECT_FALSE(PathExists(_dir / "game" / "assets/terrain/weights.png"));
        EXPECT_FALSE(PathExists(_dir / "game" / "config/weights.png"));
        EXPECT_TRUE(_evicted.empty());
    }

}  // namespace BECore::Tests
