// The workspaces an app declares in EditorWorkspaces.xml and what their ready states open.

#include <BECore/WorkspaceEntries.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/ScopedShippedConfig.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        constexpr auto kLab = "Lab"_intern;
        constexpr auto kExperiment = "Experiment"_intern;
        constexpr auto kNotes = "Notes"_intern;
        constexpr size_t kEngineCount = EnumUtils<EditorWorkspace>::Count();

        /// The flag @p state lists for @p panel; nothing when it does not list it
        Optional<bool> Flag(const WorkspaceState& state, PoolString panel) {
            const auto found = state.open.find(panel);
            return found != state.open.end() ? Optional<bool>(found->second) : std::nullopt;
        }

        /// The names of the declared workspaces, joined by a blank
        String DeclaredNames(const WorkspaceCatalog& catalog) {
            String names;
            const Span<const WorkspaceId> ids = catalog.GetIds();
            for (size_t i = kEngineCount; i < ids.size(); ++i) {
                const StringView name = ids[i].name.ToStringView();
                names += " ";
                names.append(name.begin(), name.end());
            }
            return names;
        }

        bool Docks(const ReadyWorkspace& ready, PoolString panel, WorkspaceSlot slot) {
            return eastl::any_of(ready.docks.begin(), ready.docks.end(), [&](const WorkspaceDock& dock) { return dock.panel == panel && dock.slot == slot; });
        }

    }  // namespace

    class WorkspaceCatalogTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("WorkspaceCatalog");
            MakeEmptyDirectory(_directory);
        }

        void TearDown() override {
            RemoveDirectory(_directory);
        }

        /// The catalog of a product whose config folder holds @p text as `EditorWorkspaces.xml`
        [[nodiscard]] WorkspaceCatalog Read(StringView text) {
            WriteFile(_directory / "EditorWorkspaces.xml", text);
            const ScopedShippedConfig product(_directory);
            return ReadWorkspaceCatalog();
        }

        Path _directory;
    };

    TEST_F(WorkspaceCatalogTest, AnAppsFileAddsItsWorkspacesAfterTheEnginesWithTheirDocks) {
        const WorkspaceCatalog catalog = Read(R"(<?xml version="1.0"?><root><workspaces>
            <item name="Lab" rightWidth="0.4" leftBottomHeight="0.5">
                <panels><item panel="Experiment" slot="Left"/><item panel="Viewport" slot="Center"/></panels>
            </item>
            <item name="Bench_2"><panels><item panel="Notes" slot="RightBottom"/></panels></item>
        </workspaces></root>)");

        EXPECT_EQ(DeclaredNames(catalog), " Lab Bench_2");
        ASSERT_TRUE(catalog.Find("Lab"));
        const ReadyWorkspace lab = catalog.GetReady(WorkspaceId(kLab));
        EXPECT_EQ(lab.docks.size(), 2u);
        EXPECT_TRUE(Docks(lab, kExperiment, WorkspaceSlot::Left));
        EXPECT_TRUE(Docks(lab, kViewport, WorkspaceSlot::Center));
        EXPECT_FLOAT_EQ(lab.rightWidth, 0.4f);
        EXPECT_FLOAT_EQ(lab.leftBottomHeight, 0.5f);
        EXPECT_FLOAT_EQ(lab.leftWidth, kDockLeftWidth) << "an omitted size";
        EXPECT_FALSE(lab.chatSlot);
    }

    TEST_F(WorkspaceCatalogTest, AProductWithoutTheFileHasTheEnginesWorkspacesAloneAndSaysNothing) {
        const ScopedShippedConfig product(_directory);
        const LogRecorder log;

        const WorkspaceCatalog catalog = ReadWorkspaceCatalog();
        LogEvent::Flush();

        EXPECT_EQ(catalog.GetIds().size(), kEngineCount);
        EXPECT_EQ(log.Count(LogLevel::Warning, {}), 0u);
    }

    TEST_F(WorkspaceCatalogTest, AFileThatDoesNotLoadLeavesTheEnginesWorkspaces) {
        const WorkspaceCatalog catalog = Read("<root><workspaces>");

        EXPECT_EQ(catalog.GetIds().size(), kEngineCount);
    }

    TEST_F(WorkspaceCatalogTest, ANameThatIsNoNameOrIsTakenLeavesThatWorkspaceOutAndTheRestIn) {
        const LogRecorder log;

        const WorkspaceCatalog catalog = Read(R"(<root><workspaces>
            <item name=""/><item name="2nd"/><item name="my lab"/><item name="scene"/><item name="Lab"/><item name="LAB"/><item name="Bench"/>
        </workspaces></root>)");
        LogEvent::Flush();

        EXPECT_EQ(DeclaredNames(catalog), " Lab Bench");
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "left out"}), 5u);
    }

    TEST_F(WorkspaceCatalogTest, ABadPanelIsLeftOutAndASizeOutOfBoundsIsClamped) {
        const LogRecorder log;

        const WorkspaceCatalog catalog = Read(R"(<root><workspaces><item name="Lab" leftWidth="0" rightWidth="5">
            <panels>
                <item panel="Experiment" slot="Top"/><item slot="Left"/><item panel="Notes" slot="Left"/><item panel="Notes" slot="Right"/>
            </panels>
        </item></workspaces></root>)");
        LogEvent::Flush();

        const ReadyWorkspace lab = catalog.GetReady(WorkspaceId(kLab));
        ASSERT_EQ(lab.docks.size(), 1u);
        EXPECT_TRUE(Docks(lab, kNotes, WorkspaceSlot::Left)) << "of a panel listed twice the first counts";
        EXPECT_FLOAT_EQ(lab.leftWidth, kMinDockShare);
        EXPECT_FLOAT_EQ(lab.rightWidth, kMaxDockShare);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "out of"}), 2u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "panel"}), 3u);
    }

    TEST_F(WorkspaceCatalogTest, AnAppPanelIsListedByEveryReadyStateAndOpenOnlyWhereItIsDocked) {
        WorkspaceCatalog catalog;
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Lab", {{"Experiment", "Left"}})));
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Bench", {{"Viewport", "Center"}})));

        for (const WorkspaceId& id : catalog.GetIds()) {
            EXPECT_EQ(Flag(catalog.MakeReadyState(id), kExperiment), id == WorkspaceId(kLab)) << id.name.ToStringView().data();
            EXPECT_EQ(Flag(catalog.MakeReadyState(id), kNotes), std::nullopt) << "a panel no workspace names is left alone";
        }
    }

    TEST_F(WorkspaceCatalogTest, ADocumentPanelIsLeftAloneByTheEnginesWorkspaces) {
        WorkspaceCatalog catalog;
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Lab", {{"Experiment", "Left"}})));
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Bench", {{"Viewport", "Center"}})));
        const Array<PoolString, 1> documentPanels = {kExperiment};
        catalog.SetDocumentPanels({documentPanels.data(), documentPanels.size()});

        for (const EditorWorkspace workspace : EnumUtils<EditorWorkspace>::Values()) {
            EXPECT_EQ(Flag(catalog.MakeReadyState(workspace), kExperiment), std::nullopt);
        }
        EXPECT_EQ(Flag(catalog.MakeReadyState(WorkspaceId(kLab)), kExperiment), true);
        EXPECT_EQ(Flag(catalog.MakeReadyState(Require(catalog.Find("Bench"))), kExperiment), false);
    }

    TEST_F(WorkspaceCatalogTest, WithNoDeclaredWorkspaceEveryReadyStateIsTheEnginesOwn) {
        const WorkspaceCatalog catalog;

        for (const EditorWorkspace workspace : EnumUtils<EditorWorkspace>::Values()) {
            const WorkspaceState state = catalog.MakeReadyState(workspace);
            const WorkspaceState engine = MakeReadyState(workspace);
            ASSERT_EQ(state.open.size(), engine.open.size());
            for (const auto& [panel, open] : engine.open) {
                EXPECT_EQ(Flag(state, panel), open) << panel.ToStringView().data();
            }
        }
    }

}  // namespace BECore::Tests
