#include <BECore/Cook/ContentCook.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPanelStemSuffix = "Panel";

        Path PanelsFolder() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        }

        /// The toggle rows of C++ windows: no panel asset has their command
        constexpr StringView kWindowsWithoutAsset[] = {"view.viewport", "view.sceneEditor"};

        bool IsKnownCategory(StringView name) {
            return IsKnownPanelCategory(name);
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        /// The commands the explicit `PanelMenuItem`s of the tree name, at any depth
        void CollectExplicitCommands(const Vector<IntrusivePtr<PanelElement>>& elements, Vector<String>& out) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                if (const PanelMenuItem* item = element->Cast<PanelMenuItem>()) {
                    out.push_back(item->command);
                }
                CollectExplicitCommands(element->elements, out);
            }
        }

        /// The first element of the tree that the interpreter does not draw, or null
        const PanelElement* FindUndrawn(const Vector<IntrusivePtr<PanelElement>>& elements) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                if (!PanelInterpreter::CanDraw(*element)) {
                    return element.Get();
                }
                if (const PanelElement* inner = FindUndrawn(element->elements)) {
                    return inner;
                }
            }
            return nullptr;
        }

    }  // namespace

    /// The panel files the engine ships: a typo in one is found here, not by the owner opening the panel
    TEST(PanelAssetShippedTest, EveryShippedPanelLoadsWithNoIssueUnderTheRealPredicatesAndOnlyUsesKindsTheInterpreterDraws) {
        String error;
        const Vector<Path> files = ListContentFiles(PanelsFolder(), error);
        ASSERT_TRUE(error.empty()) << error.c_str();
        ASSERT_FALSE(files.empty());

        const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
        const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
        const FunctionRef<bool(StringView)> knownCategory(IsKnownCategory);
        PanelValidationContext context;
        context.isKnownCommand = knownCommand;
        context.isKnownModel = knownModel;
        context.isKnownCategory = knownCategory;
        for (const Path& file : files) {
            const String name(file.View());
            const String stem(PathStem(file.View()));
            EXPECT_TRUE(StringView(stem).ends_with(kPanelStemSuffix)) << name.c_str() << ": a panel's file stem ends in Panel, so it cannot be a config's name";

            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(PanelsFolder() / file.View()), context);
            for (const PanelIssue& issue : loaded.issues) {
                ADD_FAILURE() << name.c_str() << ": " << issue.where.c_str() << ": " << issue.message.c_str();
            }
            ASSERT_TRUE(loaded.asset) << name.c_str();
            const PanelElement* undrawn = FindUndrawn(loaded.asset->elements);
            EXPECT_EQ(undrawn, nullptr) << name.c_str() << ": the element " << (undrawn != nullptr ? undrawn->id.c_str() : "") << " is of a kind the interpreter does not draw";
        }
    }

    /// A panel that toggles by a command sits in the menu folder of that command's row, so the menu (built from the rows) leads to it
    TEST(PanelAssetShippedTest, EveryPanelWithAToggleCommandHasTheCategoryOfItsRowAndAPlaceInTheMenu) {
        String error;
        const Vector<Path> files = ListContentFiles(PanelsFolder(), error);
        ASSERT_TRUE(error.empty()) << error.c_str();

        const PanelLoadResult menu = LoadPanelAsset(ReadFile(PanelsFolder() / "MainMenuPanel.xml"));
        ASSERT_TRUE(menu.asset);
        Vector<String> explicitCommands;
        CollectExplicitCommands(menu.asset->elements, explicitCommands);

        Vector<String> toggles;
        for (const Path& file : files) {
            const String name(file.View());
            const PanelLoadResult loaded = LoadPanelAsset(ReadFile(PanelsFolder() / file.View()));
            ASSERT_TRUE(loaded.asset) << name.c_str();
            const PanelAsset& asset = *loaded.asset;
            const bool toggled = !asset.command.empty() && asset.window != PanelWindowKind::Dialogs && asset.window != PanelWindowKind::Bar;
            if (!toggled) {
                EXPECT_TRUE(asset.category.empty()) << name.c_str() << ": a dialog, a bar and a panel with no command have no menu folder";
                continue;
            }
            toggles.push_back(asset.command);
            const EditorCommand* row = FindEditorCommand(StringView(asset.command));
            ASSERT_NE(row, nullptr) << name.c_str();
            ASSERT_FALSE(asset.category.empty()) << name.c_str() << ": a toggled panel names its category";
            EXPECT_EQ(StringView(asset.category), EditorCommandCategoryTitle(row->category)) << name.c_str() << ": the category of the asset is the category of its row";
            const bool listed = row->inMenu || std::ranges::find(explicitCommands, asset.command) != explicitCommands.end();
            EXPECT_TRUE(listed) << name.c_str() << ": no menu leads to " << asset.command.c_str();
        }

        for (const EditorCommand& row : GetEditorCommands()) {
            if (!row.inMenu || !row.id.ToStringView().starts_with("view.")) {
                continue;
            }
            const bool hasAsset = std::ranges::find(toggles, String(row.id.ToStringView())) != toggles.end();
            const bool excused = std::ranges::find(kWindowsWithoutAsset, row.id.ToStringView()) != std::end(kWindowsWithoutAsset);
            EXPECT_NE(hasAsset, excused) << row.id.CStr() << (excused ? " is a C++ window and has an asset" : " has no panel asset");
        }
    }

}  // namespace BECore::Tests
