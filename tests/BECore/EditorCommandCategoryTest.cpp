#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorCommands.h>

namespace BECore::Tests {

    namespace {

        /// A category and the ids it holds: a text ending in `*` names the ids that start with the rest, any other is one id
        struct CategoryRule {
            EditorCommandCategory category;
            Vector<StringView> ids;
        };

        const Vector<CategoryRule>& Rules() {
            static const Vector<CategoryRule> rules = {
                {EditorCommandCategory::File,
                 {"file.quit", "file.restart", "file.saveAll", "project.*", "help.openRelease", "help.updateApp", "help.cancelUpdate", "help.getEditor", "editLayer.*", "document.*"}},
                {EditorCommandCategory::Edit, {"edit.undo", "edit.redo", "view.history", "history.jump", "history.restore", "history.restoreFile", "history.restoreConfirm", "history.restoreCancel"}},
                {EditorCommandCategory::Scene,
                 {"scene.save", "sceneEditor.*", "sceneDialogs.*", "view.sceneEditor", "view.scenes", "scene.listOpened", "scene.new", "scene.open", "scene.openSave", "scene.openDiscard",
                  "scene.openCancel", "scene.delete", "scene.deleteConfirm", "scene.deleteCancel", "view.viewport", "viewport.*", "view.particleEditor", "particles.*"}},
                {EditorCommandCategory::Assets,
                 {"config.save",      "texture.save",  "view.configEditor", "configEditor.*", "view.spriteLibrary", "spriteLibrary.*", "view.assetBrowser", "assetBrowser.*",
                  "view.fileChanges", "fileChanges.*", "view.shaders",      "shaders.*",      "view.stringTable",   "stringTable.*",   "view.themeEditor",  "themeEditor.*",
                  "view.sheet",       "sheet.*",       "view.generate",     "artgen.*",       "view.artInbox",      "artInbox.*",      "view.artSources",   "artSources.*"}},
                {EditorCommandCategory::App, {"play.*", "view.app", "appPanel.*", "view.attach", "remote.*", "view.physics", "physics.*", "view.scenarios", "scenario.*"}},
                {EditorCommandCategory::Agents, {"view.agent", "terminal.*", "view.mcpConnect", "mcpConnect.*", "view.todo", "todo.*", "view.activity", "activity.*"}},
                {EditorCommandCategory::Build, {"view.export", "export.*"}},
                {EditorCommandCategory::Tools, {"view.console", "console.*", "view.profiler", "profiler.*", "view.poolStrings", "poolStrings.*", "view.fieldHelp", "fieldHelp.*"}},
                {EditorCommandCategory::View,
                 {"view.commandPalette", "view.preferences", "preferences.*", "view.resetLayout", "view.allPanels", "view.saveLayout", "view.layout*", "layouts.*", "phone.open", "view.movePanel*",
                  "view.pinPanel", "view.unpinPanel", "workspace.*", "mode.toggle"}},
            };
            return rules;
        }

        String Text(StringView text) {
            return String(text.data(), text.size());
        }

        bool Matches(StringView rule, StringView id) {
            if (rule.back() == '*') {
                return id.starts_with(rule.substr(0, rule.size() - 1));
            }
            return id == rule;
        }

        /// Every category whose rule names @p id
        Vector<EditorCommandCategory> CategoriesOf(StringView id) {
            Vector<EditorCommandCategory> found;
            for (const CategoryRule& rule : Rules()) {
                for (StringView name : rule.ids) {
                    if (Matches(name, id)) {
                        found.push_back(rule.category);
                        break;
                    }
                }
            }
            return found;
        }

        constexpr StringView kInMenu[] = {
            "scene.save",       "view.scenes",      "view.viewport",   "view.sceneEditor", "view.particleEditor", "view.assetBrowser", "view.fileChanges", "view.shaders",
            "view.stringTable", "view.themeEditor", "view.generate",   "view.artInbox",    "view.artSources",     "view.app",          "view.physics",     "view.attach",
            "terminal.newChat", "view.todo",        "view.mcpConnect", "view.activity",    "view.export",         "view.console",      "view.profiler",    "view.poolStrings",
            "view.sheet",       "view.fieldHelp",   "play.saveState",  "play.loadState",   "view.agent",          "view.allPanels",    "view.scenarios",
        };

    }  // namespace

    TEST(EditorCommandCategoryTest, EveryRowIsInTheFolderOfItsPanel) {
        for (const EditorCommand& command : GetEditorCommands()) {
            const Vector<EditorCommandCategory> found = CategoriesOf(command.id.ToStringView());
            ASSERT_EQ(found.size(), 1u) << command.id.CStr() << " matches no rule or more than one";
            EXPECT_EQ(command.category, found.front()) << command.id.CStr();
        }
    }

    TEST(EditorCommandCategoryTest, EveryRowHasOneGeneratedEntryAndTheRowTakesItsCategory) {
        const Span<const GeneratedEditorCommand> generated = GetGeneratedEditorCommands();
        HashSet<StringView> generatedIds;
        for (const GeneratedEditorCommand& entry : generated) {
            EXPECT_TRUE(generatedIds.insert(entry.id).second) << "two markers declare " << Text(entry.id);
        }
        EXPECT_EQ(generated.size(), GetEditorCommands().size());

        for (const EditorCommand& command : GetEditorCommands()) {
            Optional<EditorCommandCategory> category;
            for (const GeneratedEditorCommand& entry : generated) {
                if (entry.id == command.id.ToStringView()) {
                    category = entry.category;
                }
            }
            ASSERT_TRUE(category.has_value()) << command.id.CStr() << " has no BE_EDITOR_COMMAND entry";
            EXPECT_EQ(command.category, *category) << command.id.CStr();
        }
    }

    TEST(EditorCommandCategoryTest, EveryGeneratedEntryIsARowAndFollowsThePrefixRules) {
        for (const GeneratedEditorCommand& entry : GetGeneratedEditorCommands()) {
            const EditorCommand* row = FindEditorCommand(entry.id);
            ASSERT_NE(row, nullptr) << Text(entry.id) << " is declared with a marker and has no row in the table";
            const Vector<EditorCommandCategory> found = CategoriesOf(entry.id);
            ASSERT_EQ(found.size(), 1u) << Text(entry.id) << " matches no rule or more than one";
            EXPECT_EQ(entry.category, found.front()) << Text(entry.id);
        }
    }

    TEST(EditorCommandCategoryTest, TheMenusListExactlyTheMarkedRows) {
        Vector<StringView> marked;
        for (const EditorCommand& command : GetEditorCommands()) {
            if (command.inMenu) {
                marked.push_back(command.id.ToStringView());
            }
        }
        EXPECT_EQ(marked.size(), std::size(kInMenu));
        for (StringView id : kInMenu) {
            const EditorCommand* row = FindEditorCommand(id);
            ASSERT_NE(row, nullptr) << Text(id);
            EXPECT_TRUE(row->inMenu) << Text(id);
        }
    }

    TEST(EditorCommandCategoryTest, MenuTitlesAreNamesThatDoNotRepeat) {
        HashSet<StringView> titles;
        for (const EditorCommand& command : GetEditorCommands()) {
            if (!command.inMenu) {
                continue;
            }
            EXPECT_FALSE(command.title.empty()) << command.id.CStr();
            EXPECT_TRUE(titles.insert(command.title).second) << "two menu rows titled " << Text(command.title);
        }
    }

    TEST(EditorCommandCategoryTest, EveryCategoryHasADisplayName) {
        for (EditorCommandCategory category : EnumUtils<EditorCommandCategory>::Values()) {
            EXPECT_FALSE(EditorCommandCategoryTitle(category).empty());
        }
        EXPECT_EQ(EditorCommandCategoryTitle(EditorCommandCategory::Assets), "Assets");
    }

}  // namespace BECore::Tests
