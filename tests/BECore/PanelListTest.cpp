#include <Apps/AppEditorTools.h>
#include <Apps/AppManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/GameManager/CoreManager.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/PanelShell/PanelList.h>
#include <Widgets/EditorLayout/PanelShell/PanelShellModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ListedPanel : public IEditorPanel {
        public:
            [[nodiscard]] bool IsOpen() const override {
                return open;
            }
            void SetOpen(bool value) override {
                open = value;
            }

            bool open = false;
        };

        PanelCatalogEntry Entry(StringView id, StringView label, StringView category, StringView line, IEditorPanel& panel) {
            PanelCatalogEntry entry;
            entry.id = PoolString::Intern(id);
            entry.label = String(label);
            entry.category = String(category);
            entry.description = String(line);
            entry.command = "view.history";
            entry.panel = &panel;
            return entry;
        }

        const PanelListRow* FindRow(const PanelList& list, StringView title) {
            for (const PanelListRow& row : list.GetRows()) {
                if (StringView(row.title) == title) {
                    return &row;
                }
            }
            return nullptr;
        }

        Vector<String> Titles(const PanelList& list) {
            Vector<String> titles;
            for (const PanelListRow& row : list.GetRows()) {
                titles.push_back(row.title);
            }
            return titles;
        }

    }  // namespace

    class PanelListTest : public ::testing::Test {
    protected:
        void SetUp() override {
            _viewportHandle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kViewport, _viewport);
            _handles.push_back(PanelCatalog::GetInstance().Register(Entry("Console", "Console", "Tools", "The log", _console)));
            _handles.push_back(PanelCatalog::GetInstance().Register(Entry("Own", "Own", "", "Something of mine", _own)));
            _handles.push_back(PanelCatalog::GetInstance().Register(Entry("Scene", "Scene", "Scene", "The nodes", _scene)));
            _model.SetPanels(PanelCatalog::GetInstance().GetEntries());
        }

        void Update(const AppEditorTools* tools = nullptr) {
            _list.Update(_model, tools);
        }

        ListedPanel _viewport;
        ListedPanel _console;
        ListedPanel _own;
        ListedPanel _scene;
        EditorPanelHandle _viewportHandle;
        Vector<PanelCatalogHandle> _handles;
        PanelShellModel _model{{}};
        PanelList _list;
    };

    TEST_F(PanelListTest, HoldsTheViewportAndEveryCataloguedPanelByGroupWithTheOnesWithoutAGroupLast) {
        Update();

        EXPECT_EQ(Titles(_list), (Vector<String>{"Viewport", "Scene", "Console", "Own"}));
        const PanelListRow* const viewport = FindRow(_list, "Viewport");
        EXPECT_FALSE(viewport->pinned);
        EXPECT_FALSE(viewport->place);
        EXPECT_EQ(viewport->command, "view.viewport");
        EXPECT_EQ(FindRow(_list, "Own")->group, "Other");
        EXPECT_EQ(FindRow(_list, "Console")->group, "Tools");
        EXPECT_FALSE(FindRow(_list, "Console")->line.empty());
    }

    TEST_F(PanelListTest, TheStateOfARowFollowsThePanelAndTheModel) {
        Update();
        EXPECT_EQ(FindRow(_list, "Console")->pinned, Optional<bool>(false));

        _console.open = true;
        ASSERT_TRUE(_model.Pin("Console"_intern));
        ASSERT_TRUE(_model.Move("Console"_intern, PanelPlace::Window));
        Update();

        const PanelListRow* const console = FindRow(_list, "Console");
        EXPECT_TRUE(console->open);
        EXPECT_EQ(console->pinned, Optional<bool>(true));
        EXPECT_EQ(console->place, Optional<PanelPlace>(PanelPlace::Window));
    }

    TEST_F(PanelListTest, APanelOfADocumentIsListedOnlyWhileItLives) {
        ListedPanel document;
        PanelCatalogEntry entry = Entry("Level", "Level", "", "", document);
        entry.command.clear();
        PanelCatalogHandle handle = PanelCatalog::GetInstance().Register(std::move(entry));
        Update();
        ASSERT_NE(FindRow(_list, "Level"), nullptr);
        EXPECT_TRUE(FindRow(_list, "Level")->command.empty());

        handle.Reset();
        Update();

        EXPECT_EQ(FindRow(_list, "Level"), nullptr);
    }

    TEST_F(PanelListTest, ASearchMatchesTheTitleTheLineAndTheGroupInAnyCase) {
        _list.SetQuery("cONS");
        Update();
        EXPECT_EQ(Titles(_list), (Vector<String>{"Console"}));

        _list.SetQuery("of mine");
        Update();
        EXPECT_EQ(Titles(_list), (Vector<String>{"Own"}));

        _list.SetQuery("scene");
        Update();
        // The Viewport by its group and its line, the Scene panel by its title
        EXPECT_EQ(Titles(_list), (Vector<String>{"Viewport", "Scene"}));
    }

    TEST_F(PanelListTest, ASteadyUpdateAllocatesNothing) {
        Update();

        ExpectNoAllocations([this] { Update(); });
    }

    /// The debug panels of an app are listed with their open flag alone, and go with the app
    TEST_F(PanelListTest, ADebugPanelOfTheActiveAppIsListedAndGoneWithTheApp) {
        EngineEnvironment::EnsureCoreServices();
        AppManager::GetInstance().Initialize();
        AppManager::GetInstance().SwitchTo("FakePlain"_intern);
        for (const IntrusivePtr<IApp>& game : AppManager::GetInstance().GetAll()) {
            if (auto* fake = game->Cast<FakeControllableGame>()) {
                fake->editorTools = [](AppEditorTools& registry) {
                    AppToolPanel state;
                    state.id = "state";
                    state.title = "State";
                    state.draw = [] {};
                    registry.AddPanel(std::move(state));
                };
            }
        }
        AppManager::GetInstance().SwitchTo("FakeControllable"_intern);
        AppEditorTools& tools = AppManager::GetInstance().GetEditorTools();
        ASSERT_FALSE(tools.GetPanels().empty());

        Update(&tools);
        const PanelListRow* const row = FindRow(_list, "State");
        ASSERT_NE(row, nullptr);
        EXPECT_TRUE(row->open);
        EXPECT_EQ(row->group, "App");
        EXPECT_FALSE(row->pinned);
        EXPECT_FALSE(row->place);
        EXPECT_EQ(row->command, "fakecontrollable.view.state");
        EXPECT_FALSE(row->line.empty());

        tools.GetPanels().front()->open = false;
        Update(&tools);
        EXPECT_FALSE(FindRow(_list, "State")->open);

        AppManager::GetInstance().SwitchTo("FakePlain"_intern);
        Update(&tools);
        EXPECT_EQ(FindRow(_list, "State"), nullptr);
        AppManager::GetInstance().Shutdown();
    }

}  // namespace BECore::Tests
