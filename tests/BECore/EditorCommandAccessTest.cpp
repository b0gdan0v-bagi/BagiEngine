#include <BECore/Config/XmlDocument.h>
#include <BECore/Cook/ContentCook.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        bool TableHasRow(StringView id) {
            for (const EditorCommand& row : GetEditorCommands()) {
                if (row.id.ToStringView() == id) {
                    return true;
                }
            }
            return false;
        }

        bool TableHasRowLike(StringView entry) {
            for (const EditorCommand& row : GetEditorCommands()) {
                const StringView id = row.id.ToStringView();
                if (entry.ends_with('.') ? id.starts_with(entry) : id == entry) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    TEST(EditorCommandAccessTest, EveryDenialNamesARowOfTheTable) {
        for (const AgentDenial& denial : GetAgentDenials()) {
            EXPECT_TRUE(TableHasRowLike(denial.entry)) << String(denial.entry).c_str();
            EXPECT_FALSE(denial.reason.empty()) << String(denial.entry).c_str();
        }
    }

    TEST(EditorCommandAccessTest, TheDenylistIsTheBorderAndNothingElse) {
        Vector<String> entries;
        for (const AgentDenial& denial : GetAgentDenials()) {
            entries.emplace_back(denial.entry);
        }
        EXPECT_EQ(entries, (Vector<String>{"mcpConnect.stop", "mcpConnect.copySetup", "mcpConnect.revoke", "terminal.", "todo.signIn", "todo.discard", "todo.entries.startAgent", "help.updateApp",
                                           "help.cancelUpdate", "artgen.pasteToken", "artgen.signOut", "project.lists.folder", "project.lists.openLocal", "project.lists.openBuild"}));
    }

    TEST(EditorCommandAccessTest, TheNamedRowsAreRefusedWithAReason) {
        for (const StringView id : {"terminal.insertNode", "terminal.begin", "mcpConnect.stop", "mcpConnect.copySetup", "mcpConnect.revoke", "todo.signIn", "todo.discard", "todo.entries.startAgent",
                                    "help.updateApp", "help.cancelUpdate"}) {
            ASSERT_TRUE(TableHasRow(id)) << String(id).c_str();
            const Optional<StringView> reason = FindAgentRefusal(id);
            ASSERT_TRUE(reason.has_value()) << String(id).c_str();
            EXPECT_FALSE(reason->empty()) << String(id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, ARowThatStartsAProgramOrStopsShortOfTheBorderIsAllowed) {
        for (const StringView id : {"shaders.open",      "help.openRelease",     "help.getEditor",     "todo.entries.openDashboard", "export.openFolder",  "export.run",
                                    "export.stop",       "editLayer.export",     "export.upload",      "export.uploadAnyway",        "editLayer.discard",  "remote.attach",
                                    "remote.detach",     "view.mcpConnect",      "mcpConnect.start",   "mcpConnect.showCalls",       "preferences.rebind", "preferences.clear",
                                    "preferences.reset", "preferences.resetAll", "preferences.swap",   "preferences.cancelRebind",   "file.quit",          "file.restart",
                                    "project.open",      "project.new",          "project.new.create", "project.new.chooseFolder",   "project.lists",      "project.fetch",
                                    "project.send",      "project.send.start",   "mode.toggle"}) {
            ASSERT_TRUE(TableHasRow(id)) << String(id).c_str();
            EXPECT_FALSE(FindAgentRefusal(id).has_value()) << String(id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, ARowAddedUnderADeniedPrefixIsRefusedWithNoChange) {
        EXPECT_TRUE(FindAgentRefusal("terminal.future").has_value());
    }

    TEST(EditorCommandAccessTest, AnIdThatOnlyStartsLikeAnExactEntryIsNotRefused) {
        EXPECT_FALSE(FindAgentRefusal("todo.signInAgain").has_value());
        EXPECT_FALSE(FindAgentRefusal("mcpConnect.stopWatching").has_value());
        EXPECT_FALSE(FindAgentRefusal("terminals.list").has_value());
    }

    TEST(EditorCommandAccessTest, ARowIsAllowedUnlessListed) {
        for (const StringView id :
             {"play.play", "export.start", "spriteLibrary.add", "stringTable.addKey", "viewport.frameSelected", "preferences.commit", "view.poolStrings", "view.attach", "test.extra"}) {
            EXPECT_FALSE(FindAgentRefusal(id).has_value()) << String(id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, TheOpenedRowsThatReadAnArgumentAskForIt) {
        for (const StringView id :
             {"preferences.rebind", "preferences.clear", "preferences.reset", "mcpConnect.showCalls", "shaders.open", "project.open", "project.new.chooseFolder", "todo.entries.select"}) {
            const EditorCommandArgument* argument = FindCommandArgument(id);
            ASSERT_NE(argument, nullptr) << String(id).c_str();
            EXPECT_EQ(argument->kind, EditorArgumentKind::Text) << String(id).c_str();
            EXPECT_TRUE(argument->required) << String(id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, EveryRowOfATableThatPassesItsValueToACommandHasAnArgumentOrADenial) {
        const Path folder = Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        String error;
        const Vector<Path> files = ListContentFiles(folder, error);
        ASSERT_TRUE(error.empty()) << error.c_str();

        size_t cells = 0;
        const auto check = [&cells](const auto& self, const XmlNode& node) -> void {
            const Optional<StringView> command = node.GetAttribute("command");
            if (node.Name() == "item" && command && node.GetAttribute("argument")) {
                ++cells;
                // An agent sends the open project only (Widgets/Projects/CLAUDE.md), so a person's row is the one that passes a folder
                if (*command != "project.send") {
                    EXPECT_TRUE(FindCommandArgument(*command) != nullptr || FindAgentRefusal(*command).has_value()) << String(*command).c_str();
                }
            }
            for (const XmlNode child : node.Children()) {
                self(self, child);
            }
        };
        for (const Path& file : files) {
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromFile(folder / file.View())) << String(file.View()).c_str();
            check(check, document.GetRoot());
        }
        EXPECT_GT(cells, 0u);
    }

    TEST(EditorCommandAccessTest, EveryArgumentIsOfARowThatAnAgentMayRun) {
        for (const EditorArgumentRow& row : GetCommandArguments()) {
            EXPECT_TRUE(TableHasRow(row.id)) << String(row.id).c_str();
            EXPECT_FALSE(FindAgentRefusal(row.id).has_value()) << String(row.id).c_str();
            EXPECT_FALSE(row.argument.meaning.empty()) << String(row.id).c_str();
            EXPECT_EQ(row.argument.kind == EditorArgumentKind::Literal, !row.argument.values.empty()) << String(row.id).c_str();
            const bool indexes =
                row.argument.meaning.find("index") != StringView::npos || row.argument.meaning.find("position") != StringView::npos || row.argument.meaning.find("runtime id") != StringView::npos;
            EXPECT_EQ(row.argument.kind == EditorArgumentKind::Integer, indexes) << String(row.id).c_str() << ": an index or an id is a whole number, never a Number";
            EXPECT_EQ(FindCommandArgument(row.id), &row.argument) << String(row.id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, TheRowsOfAnExportedPackageCanDoWithoutItsPlatform) {
        for (const StringView id : {"export.openFolder", "export.run", "export.upload"}) {
            const EditorCommandArgument& argument = Require(FindCommandArgument(id));
            EXPECT_EQ(argument.kind, EditorArgumentKind::Text) << String(id).c_str();
            EXPECT_FALSE(argument.required) << String(id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, ARowThatTakesNoneHasNoArgument) {
        EXPECT_EQ(FindCommandArgument("play.play"), nullptr);
        EXPECT_EQ(FindCommandArgument("stringTable.addKey"), nullptr);
        const EditorCommandArgument* trace = FindCommandArgument("profiler.trace");
        ASSERT_NE(trace, nullptr);
        EXPECT_EQ(trace->kind, EditorArgumentKind::Literal);
        EXPECT_EQ(trace->values.size(), 5u);
    }

    TEST(EditorCommandAccessTest, TheRowsThatIndexAreWholeNumbersAndTheTimeScaleIsReal) {
        for (const StringView id : {"activity.selectNode", "history.jump", "appPanel.perform", "appPanel.call"}) {
            const EditorCommandArgument* argument = FindCommandArgument(id);
            ASSERT_NE(argument, nullptr) << String(id).c_str();
            EXPECT_EQ(argument->kind, EditorArgumentKind::Integer) << String(id).c_str();
        }
        EXPECT_EQ(Require(FindCommandArgument("play.timeScale")).kind, EditorArgumentKind::Number);
    }

    TEST(EditorCommandAccessTest, EveryRowHasAGroup) {
        for (const EditorCommand& row : GetEditorCommands()) {
            EXPECT_FALSE(GetCommandGroup(row.id.ToStringView()).empty()) << String(row.id.ToStringView()).c_str();
        }
        EXPECT_EQ(GetCommandGroup("view.poolStrings"), "view");
        EXPECT_EQ(GetCommandGroup("project.new.create"), "project");
        EXPECT_EQ(GetCommandGroup("single"), "single");
    }

    TEST(EditorCommandAccessTest, OpenSceneNeedsTheNameAndNewSceneCanDoWithoutOneAndNeitherIsRefused) {
        const EditorCommandArgument* open = FindCommandArgument("scene.open");
        const EditorCommandArgument* make = FindCommandArgument("scene.new");
        ASSERT_NE(open, nullptr);
        ASSERT_NE(make, nullptr);
        EXPECT_EQ(open->kind, EditorArgumentKind::Text);
        EXPECT_TRUE(open->required);
        EXPECT_EQ(make->kind, EditorArgumentKind::Text);
        EXPECT_FALSE(make->required);
        const EditorCommandArgument* remove = FindCommandArgument("scene.delete");
        ASSERT_NE(remove, nullptr);
        EXPECT_EQ(remove->kind, EditorArgumentKind::Text);
        EXPECT_TRUE(remove->required);
        for (const StringView id : {"view.scenes", "scene.new", "scene.open", "scene.openSave", "scene.openDiscard", "scene.openCancel", "scene.delete", "scene.deleteConfirm", "scene.deleteCancel"}) {
            EXPECT_FALSE(FindAgentRefusal(id).has_value()) << String(id).c_str();
        }
    }

    TEST(EditorCommandAccessTest, AddNodeFileNeedsTheRefAndNewNodeFileCanDoWithoutOneAndNeitherIsRefused) {
        const EditorCommandArgument* add = FindCommandArgument("sceneEditor.addNodeFile");
        const EditorCommandArgument* make = FindCommandArgument("sceneEditor.newNodeFile");
        ASSERT_NE(add, nullptr);
        ASSERT_NE(make, nullptr);
        EXPECT_EQ(add->kind, EditorArgumentKind::Text);
        EXPECT_TRUE(add->required);
        EXPECT_EQ(make->kind, EditorArgumentKind::Text);
        EXPECT_FALSE(make->required);
        for (const StringView id : {"sceneEditor.addNodeFile", "sceneEditor.newNodeFile", "sceneDialogs.newNodeFile"}) {
            EXPECT_TRUE(TableHasRow(id)) << String(id).c_str();
            EXPECT_FALSE(FindAgentRefusal(id).has_value()) << String(id).c_str();
        }
    }

}  // namespace BECore::Tests
