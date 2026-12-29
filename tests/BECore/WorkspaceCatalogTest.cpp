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
            <item name="Lab" rightWidth="0.4" centerBottomHeight="0.5">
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
        EXPECT_FLOAT_EQ(lab.centerBottomHeight, 0.5f);
    }

    TEST_F(WorkspaceCatalogTest, AWorkspaceSaysWhatIsOpenInFrontPinnedSizedAndWhetherTheChatShows) {
        const WorkspaceCatalog catalog = Read(R"(<root><workspaces>
            <item name="Lab" chat="false" leftWidth="0.2" rightWidth="0.3" centerBottomHeight="0.4" rightBottomHeight="0.6">
                <panels>
                    <item panel="Experiment" slot="Window" front="true"/>
                    <item panel="Notes" slot="CenterBottom" open="false"/>
                </panels>
                <pins><item panel="Notes"/><item panel="Console"/></pins>
            </item>
        </workspaces></root>)");

        const ReadyWorkspace lab = catalog.GetReady(WorkspaceId(kLab));
        ASSERT_EQ(lab.docks.size(), 2u);
        EXPECT_EQ(lab.docks[0].slot, WorkspaceSlot::Window);
        EXPECT_TRUE(lab.docks[0].open);
        EXPECT_TRUE(lab.docks[0].front);
        EXPECT_FALSE(lab.docks[1].open);
        EXPECT_FALSE(lab.docks[1].front);
        EXPECT_EQ(lab.chat, Optional<bool>(false));
        EXPECT_FLOAT_EQ(lab.leftWidth, 0.2f);
        EXPECT_FLOAT_EQ(lab.rightWidth, 0.3f);
        EXPECT_FLOAT_EQ(lab.centerBottomHeight, 0.4f);
        EXPECT_FLOAT_EQ(lab.rightBottomHeight, 0.6f);
        ASSERT_TRUE(lab.pins);
        ASSERT_EQ(lab.pins->size(), 2u);
        EXPECT_EQ((*lab.pins)[0], kNotes);
        EXPECT_EQ((*lab.pins)[1], "Console"_intern);
        EXPECT_EQ(Flag(catalog.MakeReadyState(WorkspaceId(kLab)), kNotes), Optional<bool>(false));
    }

    TEST_F(WorkspaceCatalogTest, WhatAWorkspaceDoesNotSayIsNotAnswered) {
        const LogRecorder log;

        const WorkspaceCatalog catalog = Read(R"(<root><workspaces>
            <item name="Lab"><panels><item panel="Experiment" slot="Left"/></panels></item>
            <item name="Bare"><pins/></item>
        </workspaces></root>)");
        LogEvent::Flush();

        const ReadyWorkspace lab = catalog.GetReady(WorkspaceId(kLab));
        ASSERT_EQ(lab.docks.size(), 1u);
        EXPECT_TRUE(lab.docks[0].open);
        EXPECT_FALSE(lab.docks[0].front);
        EXPECT_FALSE(lab.chat);
        EXPECT_FALSE(lab.pins);
        for (const float share : {lab.leftWidth, lab.rightWidth, lab.leftBottomHeight, lab.centerBottomHeight, lab.rightBottomHeight}) {
            EXPECT_EQ(share, 0.0f);
        }
        const ReadyWorkspace bare = catalog.GetReady(Require(catalog.Find("Bare")));
        ASSERT_TRUE(bare.pins) << "an empty list pins nothing, which is not the same as no list";
        EXPECT_TRUE(bare.pins->empty());
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces"}), 0u);
    }

    TEST_F(WorkspaceCatalogTest, OfTheLeftPanelsOneIsOpenTheOneInFrontElseTheFirst) {
        const LogRecorder log;
        WorkspaceCatalog catalog;
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("First", {{"Notes", "Left", false}, {"Experiment", "Left"}, {"Console", "Left"}})));
        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Front", {{"Notes", "Left"}, {"Experiment", "Left", std::nullopt, true}, {"Console", "Left", std::nullopt, true}})));
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces"}), 0u) << "closing a panel nobody called open is no problem";

        const auto open = [&catalog](StringView workspace) {
            String names;
            for (const WorkspaceDock& dock : catalog.GetReady(Require(catalog.Find(workspace))).docks) {
                if (dock.open) {
                    const StringView name = dock.panel.ToStringView();
                    names.append(name.begin(), name.end());
                }
            }
            return names;
        };
        EXPECT_EQ(open("First"), "Experiment");
        EXPECT_EQ(open("Front"), "Experiment");

        ASSERT_TRUE(catalog.Add(MakeWorkspaceEntry("Both", {{"Notes", "Left", true}, {"Experiment", "Left", true}})));
        LogEvent::Flush();
        EXPECT_EQ(open("Both"), "Notes");
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Experiment", "open on the left"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces"}), 1u);
    }

    TEST_F(WorkspaceCatalogTest, ASlotThatAPanelCannotStandInIsReadAsAnotherWithOneLineEach) {
        const LogRecorder log;

        const WorkspaceCatalog catalog = Read(R"(<root><workspaces><item name="Lab" leftBottomHeight="0.5">
            <panels>
                <item panel="Viewport" slot="Left"/><item panel="Experiment" slot="LeftBottom"/><item panel="Notes" slot="Center"/>
                <item panel="Console" slot="Right"/><item panel="History" slot="RightBottom" open="true"/>
            </panels>
        </item></workspaces></root>)");
        LogEvent::Flush();

        const ReadyWorkspace lab = catalog.GetReady(WorkspaceId(kLab));
        EXPECT_TRUE(Docks(lab, kViewport, WorkspaceSlot::Center));
        EXPECT_TRUE(Docks(lab, kExperiment, WorkspaceSlot::CenterBottom));
        EXPECT_TRUE(Docks(lab, kNotes, WorkspaceSlot::CenterBottom));
        EXPECT_TRUE(Docks(lab, "Console"_intern, WorkspaceSlot::Right));
        EXPECT_TRUE(Docks(lab, "History"_intern, WorkspaceSlot::Right));
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "History", "RightBottom", "put in Right"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "History", "open on the right"}), 1u) << "one panel is open in the right column too";
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "slot Left is read as Center"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Experiment", "LeftBottom"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "Notes", "CenterBottom"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "leftBottomHeight", "centerBottomHeight"}), 1u);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces"}), 6u);
    }

    TEST_F(WorkspaceCatalogTest, APinWithNoPanelOrOfOneNamedBeforeIsLeftOut) {
        const LogRecorder log;

        const WorkspaceCatalog catalog = Read(R"(<root><workspaces><item name="Lab">
            <pins><item panel="Notes"/><item/><item panel="Notes"/><item panel="Experiment"/></pins>
        </item></workspaces></root>)");
        LogEvent::Flush();

        const ReadyWorkspace lab = catalog.GetReady(WorkspaceId(kLab));
        ASSERT_TRUE(lab.pins);
        ASSERT_EQ(lab.pins->size(), 2u);
        EXPECT_EQ((*lab.pins)[1], kExperiment);
        EXPECT_EQ(log.Count(LogLevel::Warning, {"EditorWorkspaces", "pin of"}), 2u);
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

    TEST_F(WorkspaceCatalogTest, TheWindowNameOfAnIdNoPanelHasIsAnEmptyText) {
        const StringView name = WorkspaceWindowName("NoSuchPanel"_intern);

        EXPECT_TRUE(name.empty());
        ASSERT_NE(name.data(), nullptr);
        EXPECT_EQ(name.data()[0], '\0');
    }

}  // namespace BECore::Tests
