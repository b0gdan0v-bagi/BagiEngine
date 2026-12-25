#include <BECore/Cook/ContentCook.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <Common/Printers.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/IconTable.h>
#include <Widgets/EditorLayout/PhoneLayoutModel.h>
#include <Widgets/EditorLayout/PhonePanelTable.h>
#include <Widgets/EditorLayout/WorkspaceCatalog.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        using namespace EditorPanelIds;

        const PoolString kGamePage = "ChessBoard"_intern;
        const PoolString kOtherGamePage = "ChessClock"_intern;
        const PoolString kExport = "Export"_intern;

        Span<const PoolString> Ids(const Vector<PoolString>& ids) {
            return {ids.data(), ids.size()};
        }

        Vector<PoolString> PagesOf(const PhoneLayoutModel& model) {
            const Span<const PoolString> pages = model.GetPages();
            return Vector<PoolString>(pages.begin(), pages.end());
        }

        Path PanelsFolder() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels";
        }

        /// The ids the engine's panel assets carry
        HashSet<String> ShippedAssetIds() {
            HashSet<String> ids;
            String error;
            const Vector<Path> files = ListContentFiles(PanelsFolder(), error);
            EXPECT_TRUE(error.empty()) << error.c_str();
            for (const Path& file : files) {
                const PanelLoadResult loaded = LoadPanelAsset(ReadFile(PanelsFolder() / file.View()), {});
                if (loaded.asset) {
                    ids.insert(loaded.asset->id);
                }
            }
            return ids;
        }

    }  // namespace

    TEST(PhoneLayoutModelTest, TheViewportIsThePageAtTheStart) {
        PhoneLayoutModel model;
        EXPECT_EQ(model.GetCurrent(), kViewport);
        EXPECT_TRUE(model.GetPages().empty());
    }

    TEST(PhoneLayoutModelTest, TheOpenPanelsAreOfferedInTheOrderOfTheTableThenTheGamesInTheOrderTheyWereGiven) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kOtherGamePage, kConsole, kGamePage, kViewport, kSceneEditor}));

        EXPECT_EQ(PagesOf(model), (Vector<PoolString>{kViewport, kSceneEditor, kConsole, kOtherGamePage, kGamePage}));
    }

    TEST(PhoneLayoutModelTest, APanelTheTableHidesIsNeverOfferedAndCannotBeOpened) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport, kSpriteLibrary, kGenerate, kExport}));

        EXPECT_EQ(PagesOf(model), (Vector<PoolString>{kViewport}));
        EXPECT_FALSE(model.Open(kSpriteLibrary));
        EXPECT_EQ(model.GetCurrent(), kViewport);
    }

    TEST(PhoneLayoutModelTest, AClosedOrUnknownPanelCannotBeOpened) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport, kSceneEditor}));

        EXPECT_FALSE(model.Open(kConsole)) << "closed";
        EXPECT_FALSE(model.Open(kGamePage)) << "unknown";
        EXPECT_EQ(model.GetCurrent(), kViewport);
        EXPECT_TRUE(model.Open(kSceneEditor));
        EXPECT_EQ(model.GetCurrent(), kSceneEditor);
    }

    TEST(PhoneLayoutModelTest, APanelThatWasOpenedBecomesThePageButTheFirstCallOnlyLearnsTheSet) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport, kSceneEditor, kConfigEditor}));
        EXPECT_EQ(model.GetCurrent(), kViewport) << "panels open at the start are no opening";

        model.SetOpenPanels(Ids({kViewport, kSceneEditor, kConfigEditor, kConsole}));
        EXPECT_EQ(model.GetCurrent(), kConsole);

        EXPECT_TRUE(model.Open(kSceneEditor));
        model.SetOpenPanels(Ids({kViewport, kSceneEditor, kConfigEditor, kConsole}));
        EXPECT_EQ(model.GetCurrent(), kSceneEditor) << "nothing was opened";
    }

    TEST(PhoneLayoutModelTest, OfSeveralPanelsOpenedAtOnceTheLastOneBecomesThePageAndAHiddenOneNone) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport}));
        model.SetOpenPanels(Ids({kViewport, kConsole, kSceneEditor}));
        EXPECT_EQ(model.GetCurrent(), kSceneEditor);

        model.SetOpenPanels(Ids({kViewport, kConsole, kSceneEditor, kThemeEditor}));
        EXPECT_EQ(model.GetCurrent(), kSceneEditor) << "the Phone layout hides the Theme Editor";
    }

    TEST(PhoneLayoutModelTest, ThePageFallsBackToTheViewportWhenItClosesElseToTheFirstOffered) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport, kSceneEditor, kConsole}));
        ASSERT_TRUE(model.Open(kConsole));

        model.SetOpenPanels(Ids({kViewport, kSceneEditor}));
        EXPECT_EQ(model.GetCurrent(), kViewport);

        model.SetOpenPanels(Ids({kConsole, kSceneEditor}));
        EXPECT_EQ(model.GetCurrent(), kConsole) << "the first of the table's order, there being no Viewport";
        ASSERT_TRUE(model.Open(kSceneEditor));

        model.SetOpenPanels(Ids({kConsole}));
        EXPECT_EQ(model.GetCurrent(), kConsole);
    }

    TEST(PhoneLayoutModelTest, NotifyOpenedMakesAPanelThePageEvenBeforeTheNextSetOfOpenPanels) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport}));

        model.NotifyOpened(kGamePage);
        EXPECT_EQ(model.GetCurrent(), kGamePage);
        EXPECT_EQ(PagesOf(model), (Vector<PoolString>{kViewport, kGamePage}));

        model.NotifyOpened(kSpriteLibrary);
        EXPECT_EQ(model.GetCurrent(), kGamePage) << "a hidden panel is no page";
    }

    TEST(PhoneLayoutModelTest, TheViewListsThePagesWithTheirTitlesAndIconsAndMarksTheCurrentOne) {
        PhoneLayoutModel model;
        model.SetOpenPanels(Ids({kViewport, kConsole, kGamePage}));
        ASSERT_TRUE(model.Open(kConsole));

        PhonePagesView view;
        model.FillView(view, model.GetPages());

        ASSERT_EQ(view.pages.size(), 3u);
        EXPECT_EQ(view.pages[0].id, "Viewport");
        EXPECT_EQ(view.pages[0].title, "Viewport");
        EXPECT_FALSE(view.pages[0].current);
        EXPECT_EQ(view.pages[1].id, "Console");
        EXPECT_FALSE(view.pages[1].icon.empty());
        EXPECT_TRUE(view.pages[1].current);
        EXPECT_EQ(view.pages[2].title, "ChessBoard") << "a panel of a game is named by its id";
        EXPECT_TRUE(view.pages[2].icon.empty());
        EXPECT_EQ(view.title, "Console");
    }

    TEST(PhonePanelTableTest, ThePoliciesOfTheStartingTable) {
        EXPECT_EQ(GetPhonePolicy(kViewport), PhonePolicy::Shown);
        EXPECT_EQ(GetPhonePolicy(kProfiler), PhonePolicy::Simplified);
        EXPECT_EQ(GetPhonePolicy(kFieldHelp), PhonePolicy::Simplified);
        EXPECT_EQ(GetPhonePolicy(kSpriteLibrary), PhonePolicy::Hidden);
        EXPECT_EQ(GetPhonePolicy(kExport), PhonePolicy::Hidden);
        EXPECT_EQ(GetPhonePolicy(kGamePage), PhonePolicy::Shown) << "a panel the table lacks is offered";
    }

    TEST(PhonePanelTableTest, EveryRowNamesAPanelOfTheEngineByAnIdAndAnIconThatExist) {
        const HashSet<String> assets = ShippedAssetIds();
        ASSERT_FALSE(assets.empty());
        HashSet<PoolString> seen;
        for (const PhonePanelRow& row : GetPhonePanelTable()) {
            const String id(row.id.ToStringView());
            bool known = assets.find(id) != assets.end();
            for (const WorkspacePanel& panel : GetWorkspacePanels()) {
                known = known || panel.id == row.id;
            }
            EXPECT_TRUE(known) << id.c_str() << " is neither a docked panel of the workspaces nor the id of a panel asset";
            EXPECT_NE(FindIcon(row.icon), nullptr) << id.c_str() << ": no icon '" << String(row.icon).c_str() << "' in the icon table";
            EXPECT_FALSE(row.title.empty()) << id.c_str();
            EXPECT_TRUE(seen.insert(row.id).second) << id.c_str() << " is listed twice";
        }
    }

    TEST(PhonePanelTableTest, EveryDockedPanelOfTheWorkspacesHasARow) {
        for (const WorkspacePanel& panel : GetWorkspacePanels()) {
            EXPECT_NE(FindPhonePanelRow(panel.id), nullptr) << String(panel.id.ToStringView()).c_str() << ": say what it is in the Phone layout";
        }
    }

}  // namespace BECore::Tests
