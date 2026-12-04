#include <BECore/AssetInspectorProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kBoard = "assets/board.png";
        constexpr const char* kNotes = "assets/notes.json";  // a file no inspector type takes
        constexpr const char* kBoardWindow = "board.png###AssetInspector/assets/board.png";
        constexpr const char* kSceneFile = "config/SceneConfig.xml";

    }  // namespace

    /// `asset_open` and `asset_inspectors` of a widget over a content root and a ControlService of its own, with a probe inspector for textures
    class AssetInspectorControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _dir = TestTempDirectory("assetinspectorcontrol");
            MakeEmptyDirectory(_dir);
            WriteFile(_dir / kBoard, "x");
            WriteFile(_dir / kNotes, "x");
            WriteFile(_dir / kSceneFile, "<root/>");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());

            _widget = New<AssetInspectorWidget>();
            _widget->GetHost().SetFileSystem(_fileSystem);
            _widget->GetHost().SetRegistry(_registry);
            _widget->SetControlService(_service);
            XmlDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromString("<widget/>"));
            ASSERT_TRUE(_widget->Initialize(deserializer));
        }

        void TearDown() override {
            _widget.Reset();
            RemoveDirectory(_dir);
        }

        ControlReply Call(StringView method, StringView params = {}) {
            return CallControlText(_service, 1, method, params);
        }

        ControlReply Open(StringView path) {
            return Call("asset_open", Format("{{\"path\":\"{}\"}}", path));
        }

        Path _dir;
        FileSystem _fileSystem;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        ControlService _service;
        IntrusivePtr<AssetInspectorWidget> _widget;
    };

    TEST_F(AssetInspectorControlTest, OpenMakesTheWindowAndAnswersItsName) {
        const ControlReply reply = Open(kBoard);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), R"({"inspector":"probe","kind":"Texture","path":"assets/board.png","window":"board.png###AssetInspector/assets/board.png"})");
        ASSERT_EQ(_widget->GetHost().GetWindows().size(), 1u);
        EXPECT_EQ(Require(_widget->GetHost().Find(kBoard)).title, kBoardWindow);
    }

    TEST_F(AssetInspectorControlTest, OpenOfAnOpenAssetAsksForTheFocusOfItsWindow) {
        ASSERT_TRUE(Open(kBoard).IsOk());
        AssetInspectorWindow& window = Require(_widget->GetHost().Find(kBoard));
        window.focusRequested = false;

        const ControlReply reply = Open(kBoard);

        ASSERT_TRUE(reply.IsOk());
        EXPECT_EQ(StringOf(reply.Result(), "window"), kBoardWindow);
        EXPECT_TRUE(window.focusRequested);
        EXPECT_EQ(_probes.made, 1);
    }

    TEST_F(AssetInspectorControlTest, ASceneFileIsShownByTheSceneEditor) {
        const ControlReply reply = Open(kSceneFile);

        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();
        EXPECT_EQ(reply.Result().Raw(), R"({"inspector":"","kind":"Scene","path":"config/SceneConfig.xml","window":"Scene Editor"})");
        EXPECT_TRUE(_widget->GetHost().GetWindows().empty());
    }

    TEST_F(AssetInspectorControlTest, TheListHoldsTheOpenWindowsByPathWithTheirUnsavedFlags) {
        EXPECT_EQ(Call("asset_inspectors").Result().Raw(), R"({"inspectors":[]})");
        ASSERT_TRUE(Open(kNotes).IsOk());
        ASSERT_TRUE(Open(kBoard).IsOk());
        ProbeInspector* const board = _probes.Find(kBoard);
        ASSERT_NE(board, nullptr);
        board->unsaved = true;

        const ControlReply reply = Call("asset_inspectors");

        ASSERT_TRUE(reply.IsOk());
        EXPECT_EQ(reply.Result().Raw(), R"({"inspectors":[{"dirty":true,"inspector":"probe","kind":"Texture","path":"assets/board.png","window":"board.png###AssetInspector/assets/board.png"},)"
                                        R"({"dirty":false,"inspector":"","kind":"Other","path":"assets/notes.json","window":"notes.json###AssetInspector/assets/notes.json"}]})");

        AssetInspectorHost::Close(Require(_widget->GetHost().Find(kBoard)));

        const ControlReply after = Call("asset_inspectors");
        EXPECT_EQ(after.Result().Raw(), R"({"inspectors":[{"dirty":false,"inspector":"","kind":"Other","path":"assets/notes.json","window":"notes.json###AssetInspector/assets/notes.json"}]})");
    }

    TEST_F(AssetInspectorControlTest, APathThatIsNoStringIsInvalidParams) {
        EXPECT_EQ(Call("asset_open").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("asset_open", R"({"path":7})").ErrorCode(), "invalid_params");
        EXPECT_TRUE(_widget->GetHost().GetWindows().empty());
    }

    TEST_F(AssetInspectorControlTest, APathThatIsNoListedAssetIsRefusedAndNeverInterned) {
        const String unknown = Format("assets/{}.png", FreshText("nosuchasset"));

        const ControlReply reply = Open(unknown);

        EXPECT_EQ(reply.ErrorCode(), AssetInspectorControlErrors::kAssetNotFound);
        EXPECT_NE(reply.ErrorMessage().find(unknown), String::npos) << reply.ErrorMessage().c_str();
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());
        EXPECT_EQ(Open("assets/../assets/board.png").ErrorCode(), AssetInspectorControlErrors::kAssetNotFound);
        EXPECT_TRUE(_widget->GetHost().GetWindows().empty());
    }

    TEST_F(AssetInspectorControlTest, TheMethodsGoWithTheWidget) {
        _widget.Reset();

        EXPECT_EQ(Open(kBoard).ErrorCode(), "unknown_method");
        EXPECT_EQ(Call("asset_inspectors").ErrorCode(), "unknown_method");
    }

}  // namespace BECore::Tests
