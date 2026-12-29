#include <BECore/AssetFakePanel.h>
#include <BECore/Cook/ContentCook.h>
#include <BECore/PanelBindingProbe.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/TestAppDocument.h>
#include <BECore/Widgets/PanelAssets/PanelControlSurface.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/Find/CommandReach.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A button that needs `p.flag`, and a button that names the open command of another panel but cannot be pressed
        constexpr StringView kButtonAsset = R"(<PanelAsset id="Buttons" title="Buttons" command="view.fileChanges" open="false">
  <sources><source name="p" model="Probe"/></sources>
  <elements>
    <element type="PanelButton" id="rescan" text="Rescan" command="fileChanges.rescan" enableWhen="p.flag"/>
    <element type="PanelButton" id="files" text="Files" command="view.assetBrowser" enableWhen="p.flag"/>
    <element type="PanelDropdown" id="more" text="More" openCommand="fileChanges.applyAll">
      <elements>
        <element type="PanelText" id="text" text="Nothing"/>
      </elements>
    </element>
  </elements>
</PanelAsset>)";

        constexpr StringView kEmptyAsset = R"(<PanelAsset id="Empty" title="Empty" open="false"><elements/></PanelAsset>)";

        /// A document with one more command, `reset`, which takes no argument
        class ResettableDocument : public TestAppDocument {
        public:
            using TestAppDocument::TestAppDocument;

            void DeclareCommands(Vector<AppDocumentCommand>& commands) override {
                TestAppDocument::DeclareCommands(commands);
                AppDocumentCommand& reset = commands.emplace_back();
                reset.name = "reset";
                reset.title = "Reset";
                reset.run = [](StringView) -> AppDocumentResult { return {}; };
            }
        };

        class CommandReachTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void TearDown() override {
                AppDocuments::DestroyInstance();
            }

            /// The answer for the row of the table with @p id
            bool CanRun(StringView id) {
                const EditorCommand* const command = FindEditorCommand(id);
                EXPECT_NE(command, nullptr) << String(id).c_str();
                return command != nullptr && _reach.CanRun(*command);
            }

            CommandReach _reach;
        };

    }  // namespace

    TEST_F(CommandReachTest, TheListItselfAndWhatTheHostDoesNotOfferCannotRun) {
        EXPECT_FALSE(CanRun("view.commandPalette"));
        EXPECT_TRUE(CanRun("file.restart"));
        const ScopedEditorHost host(EditorHostKind::Browser);
        EXPECT_FALSE(CanRun("file.restart"));
    }

    TEST_F(CommandReachTest, ARowThatNeedsAnArgumentCannotRunButForTheOneThatAsksForIt) {
        const ScopedProjectTemplates templates(true);
        EXPECT_FALSE(CanRun("phone.open"));
        EXPECT_FALSE(CanRun("assetBrowser.reveal"));
        EXPECT_TRUE(CanRun("sceneEditor.newNodeFile")) << "its argument is optional: without one a dialog opens";
        EXPECT_TRUE(CanRun("project.open")) << "a person's run asks for the folder";
    }

    TEST_F(CommandReachTest, ARowOfAChatWindowReachesNobody) {
        EXPECT_FALSE(CanRun("terminal.insertNode"));
        EXPECT_TRUE(CanRun("terminal.newChat"));
    }

    TEST_F(CommandReachTest, AButtonThatCodeDrawsNeedsItsPanelOpen) {
        EXPECT_FALSE(CanRun("console.clearOutput")) << "no panel at all";
        AssetFakePanel console("ConsolePanel", "view.console", kEmptyAsset);
        console.open = false;
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(console);
        EXPECT_FALSE(CanRun("console.clearOutput"));
        console.open = true;
        EXPECT_TRUE(CanRun("console.clearOutput"));
    }

    TEST_F(CommandReachTest, ACommandOfADocumentKindNeedsItsDocument) {
        AppDocuments& documents = AppDocuments::GetInstance();
        IntrusivePtr<ResettableDocument> added = New<ResettableDocument>("number"_intern);
        TestAppDocument& document = *added;
        document.files[String("first")] = 1;
        ASSERT_TRUE(documents.Add(std::move(added)));
        const AppDocumentCommandEntry* const reset = documents.FindCommand("number.reset");
        const AppDocumentCommandEntry* const open = documents.FindCommand("number.open");
        ASSERT_NE(reset, nullptr);
        ASSERT_NE(open, nullptr);
        const EditorCommand resetRow{reset->id, EditorCommandCategory::App, "Reset", std::nullopt, false};
        const EditorCommand openRow{open->id, EditorCommandCategory::App, "Open", std::nullopt, false};

        EXPECT_TRUE(_reach.CanRun(openRow)) << "it opens the Documents dialog at the kind";
        EXPECT_FALSE(_reach.CanRun(resetRow));
        ASSERT_TRUE(documents.RequestOpen(document, "first").has_value());
        EXPECT_TRUE(_reach.CanRun(resetRow));
    }

    TEST_F(CommandReachTest, ARowTheAssetsNameNeedsAButtonThatCanBePressed) {
        PanelProbe probe;
        AssetFakePanel panel("Buttons", "view.fileChanges", kButtonAsset);
        const PanelSourceHandle source = panel.sources.Register("p", [&probe] { return TypedRef::Of(probe); });
        panel.open = false;
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(panel);

        probe.flag = true;
        EXPECT_FALSE(CanRun("fileChanges.rescan")) << "the panel is closed";
        EXPECT_TRUE(CanRun("view.fileChanges")) << "the panel's own command works while it is closed";
        panel.open = true;
        EXPECT_TRUE(CanRun("fileChanges.rescan"));
        EXPECT_FALSE(CanRun("fileChanges.applyAll")) << "an opening is no press";
    }

    TEST_F(CommandReachTest, TheOpenCommandOfAPanelRunsWhateverElseNamesIt) {
        AssetFakePanel buttons("Buttons", "view.fileChanges", kButtonAsset);
        AssetFakePanel files("AssetBrowserPanel", "view.assetBrowser", kEmptyAsset);
        buttons.open = false;
        const PanelControlHandle first = PanelControlRegistry::GetInstance().Register(buttons);
        EXPECT_FALSE(CanRun("view.assetBrowser")) << "only a button nobody can press";
        const PanelControlHandle second = PanelControlRegistry::GetInstance().Register(files);
        EXPECT_TRUE(CanRun("view.assetBrowser"));
    }

    TEST_F(CommandReachTest, ARowNoAssetNamesRuns) {
        const EditorCommand fromAnApp{"game.cheat"_intern, EditorCommandCategory::App, "Game: Cheat", std::nullopt, false};
        EXPECT_TRUE(_reach.CanRun(fromAnApp));
    }

    TEST_F(CommandReachTest, TheStaticTablesNameRowsOfTheCommandTable) {
        for (const PoolString id : GetChatWindowCommands()) {
            EXPECT_NE(FindEditorCommand(id), nullptr) << id.CStr();
        }
        for (const CodeButtonCommand& row : GetCodeButtonCommands()) {
            EXPECT_NE(FindEditorCommand(row.command), nullptr) << row.command.CStr();
        }
    }

    // A row the assets name but never as something to click is left out of the search: a button that moves must not drop one unseen
    TEST_F(CommandReachTest, TheShippedAssetsGiveEveryCommandTheyNameSomethingToClick) {
        const Path folder = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        String error;
        const Vector<Path> files = ListContentFiles(folder, error);
        ASSERT_TRUE(error.empty()) << error.c_str();

        Vector<IntrusivePtr<PanelAsset>> assets;
        for (const Path& file : files) {
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(folder / file.View()));
            ASSERT_TRUE(loaded.asset) << String(file.View()).c_str();
            assets.push_back(loaded.asset);
        }
        Vector<String> namedByAssets;
        for (const IntrusivePtr<PanelAsset>& asset : assets) {
            for (String& name : CollectPanelCommands(*asset)) {
                namedByAssets.push_back(std::move(name));
            }
        }
        Vector<String> unclickable;
        for (const EditorCommand& command : GetEditorCommands()) {
            const StringView id = command.id.ToStringView();
            const bool named = eastl::any_of(namedByAssets.begin(), namedByAssets.end(), [id](const String& name) { return StringView(name) == id; });
            bool clickable = false;
            for (const IntrusivePtr<PanelAsset>& asset : assets) {
                clickable = clickable || HasPressFor(*asset, id) || StringView(asset->command) == id;
            }
            if (named && !clickable) {
                unclickable.emplace_back(id);
            }
        }
        // Each of these is what a field, a dialog's Enter or the opening of a list runs
        EXPECT_EQ(unclickable, (Vector<String>{"sceneEditor.renameNode", "artgen.saveAsOpened", "spriteLibrary.rename", "spriteLibrary.atlasName", "preferences.commit", "layouts.menuOpened",
                                               "layouts.saveDialog.enter", "scene.listOpened"}));
    }

}  // namespace BECore::Tests
