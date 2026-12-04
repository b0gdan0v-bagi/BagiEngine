#include <BECore/AssetInspectorProbe.h>
#include <BECore/FileSystem/FileSystem.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/AssetInspector/AssetInspectorHost.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The host over a content root on disk and a registry of its own, whose only type takes the textures
    class AssetInspectorHostTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _dir = TestTempDirectory("assetinspectorhost");
            MakeEmptyDirectory(_dir);
            Write("assets/board.png");
            Write("assets/notes.json");
            Write("assets/readme.txt");
            Write("config/SceneConfig.xml", "<root/>");
            _fileSystem.AddContentRoot(_dir);
            _fileSystem.Initialize();
            _registry.RegisterKind("probe"_intern, AssetKind::Texture, _probes.Factory());
            _host.SetFileSystem(_fileSystem);
            _host.SetRegistry(_registry);
        }

        void TearDown() override {
            RemoveDirectory(_dir);
        }

        void Write(StringView file, StringView text = "x") {
            WriteFile(_dir / file, text);
        }

        AssetInspectorWindow& Opened(StringView path) {
            const AssetOpenResult result = _host.Open(path);
            EXPECT_EQ(result.outcome, AssetOpenOutcome::Opened) << result.refusal.c_str();
            return Require(result.window);
        }

        Path _dir;
        FileSystem _fileSystem;
        InspectorProbes _probes;
        AssetInspectorRegistry _registry;
        AssetInspectorHost _host;
    };

    TEST_F(AssetInspectorHostTest, AWindowKeepsTheAssetTheInspectorOfItsTypeAndTheRealFile) {
        const AssetInspectorWindow& window = Opened("assets/board.png");

        EXPECT_EQ(window.path.ToStringView(), "assets/board.png");
        EXPECT_EQ(window.kind, AssetKind::Texture);
        EXPECT_EQ(window.inspectorId, "probe"_intern);
        EXPECT_EQ(window.title, "board.png###AssetInspector/assets/board.png");
        EXPECT_EQ(window.file, _fileSystem.ResolvePath("assets/board.png"));
        EXPECT_TRUE(window.focusRequested);
        ASSERT_EQ(_probes.made, 1);
        EXPECT_NE(_probes.Find("assets/board.png"), nullptr);
    }

    TEST_F(AssetInspectorHostTest, AFileNoTypeTakesGetsAWindowWithTheCommonPartAlone) {
        const AssetInspectorWindow& window = Opened("assets/notes.json");

        EXPECT_TRUE(window.inspectorId.Empty());
        EXPECT_FALSE(window.inspector);
        EXPECT_EQ(_probes.made, 0);
    }

    TEST_F(AssetInspectorHostTest, ASecondOpenAsksForTheFocusOfTheWindowThatIsOpen) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        window.focusRequested = false;

        const AssetOpenResult again = _host.Open("assets/board.png");

        EXPECT_EQ(again.outcome, AssetOpenOutcome::Raised);
        EXPECT_EQ(again.window, &window);
        EXPECT_TRUE(window.focusRequested);
        EXPECT_EQ(_host.GetWindows().size(), 1u);
        EXPECT_EQ(_probes.made, 1);
    }

    TEST_F(AssetInspectorHostTest, ASceneFileGetsNoWindow) {
        const AssetOpenResult result = _host.Open("config/SceneConfig.xml");

        EXPECT_EQ(result.outcome, AssetOpenOutcome::Scene);
        EXPECT_EQ(result.window, nullptr);
        EXPECT_TRUE(_host.GetWindows().empty());
    }

    TEST_F(AssetInspectorHostTest, OnlyAPathTheCatalogListsIsOpenedAndARefusedOneIsNeverInterned) {
        const String unknown = Format("assets/{}.png", FreshText("nosuchasset"));
        for (const StringView path : {StringView(unknown), StringView("assets/readme.txt"), StringView("assets/../assets/board.png"), StringView("board.png"), StringView("assets"), StringView()}) {
            const AssetOpenResult result = _host.Open(path);
            EXPECT_EQ(result.outcome, AssetOpenOutcome::Refused) << String(path).c_str();
            EXPECT_FALSE(result.refusal.empty()) << String(path).c_str();
        }
        EXPECT_TRUE(_host.GetWindows().empty());
        EXPECT_FALSE(PoolString::Find(StringView(unknown)).has_value());
    }

    TEST_F(AssetInspectorHostTest, AFileMadeAfterAnEarlierOpenIsListed) {
        Opened("assets/board.png");
        Write("assets/late.png");

        EXPECT_EQ(_host.Open("assets/late.png").outcome, AssetOpenOutcome::Opened);
    }

    TEST_F(AssetInspectorHostTest, TheUsersAreReadOnOpenAndOnAskingOnly) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        ASSERT_TRUE(window.references.uses.empty());
        Write("config/GameConfig.xml", "<GameConfig texture=\"assets/board.png\"/>");

        EXPECT_EQ(_host.Open("assets/board.png").outcome, AssetOpenOutcome::Raised);
        EXPECT_TRUE(window.references.uses.empty()) << "raising reads nothing";

        _host.CheckReferences(window);
        ASSERT_EQ(window.references.uses.size(), 1u);
        EXPECT_EQ(At(window.references.uses, 0).file, "config/GameConfig.xml");
    }

    TEST_F(AssetInspectorHostTest, AClosedWindowIsDestroyedOnlyWhenThePendingWorkIsApplied) {
        Opened("assets/board.png");
        AssetInspectorWindow& notes = Opened("assets/notes.json");
        AssetInspectorHost::Close(Require(_host.Find("assets/board.png")));

        EXPECT_EQ(_probes.destroyed, 0) << "the frame that closed it may still name what it drew";
        EXPECT_EQ(_host.GetWindows().size(), 2u);

        _host.ApplyPending();

        EXPECT_EQ(_probes.destroyed, 1);
        EXPECT_EQ(_host.Find("assets/board.png"), nullptr);
        EXPECT_EQ(_host.Find("assets/notes.json"), &notes);
    }

    TEST_F(AssetInspectorHostTest, AWindowOpenedAgainBeforeItWasDestroyedKeepsItsInspector) {
        AssetInspectorWindow& window = Opened("assets/board.png");
        AssetInspectorHost::Close(window);

        const AssetOpenResult again = _host.Open("assets/board.png");
        _host.ApplyPending();

        EXPECT_EQ(again.outcome, AssetOpenOutcome::Opened);
        EXPECT_EQ(_host.Find("assets/board.png"), &window);
        EXPECT_EQ(_probes.made, 1);
        EXPECT_EQ(_probes.destroyed, 0);
    }

}  // namespace BECore::Tests
