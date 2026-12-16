#include <BECore/File/File.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/RefCounted/New.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/TodoFakeTransport.h>
#include <BECore/TodoFakeWorkersSource.h>
#include <BECore/Widgets/PanelAssets/PanelAssetLoader.h>
#include <BECore/Widgets/PanelAssets/PanelBinding.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelCondition.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/Todo/TodoEntriesModel.h>
#include <Widgets/Todo/TodoLogin.h>
#include <Widgets/Todo/TodoPanelModel.h>
#include <Widgets/Todo/TodoWorkersModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAddress = "https://todo.example.org";
        constexpr StringView kAreas = R"([{"id": "engine", "title": "Engine"}])";
        constexpr StringView kSource = "todo";
        constexpr StringView kEntriesSource = "entries";
        constexpr StringView kWorkersSource = "workers";
        constexpr StringView kWorkers = R"({"store": "ok", "usage": {"total": {"total": 2500000}, "recent": {"total": 12000}, "recentMinutes": 10},
            "workers": [{"name": "w1", "active": true, "head": {"branch": "todo/x", "commit": "abc123"}, "entry": {"id": "e-1", "title": "A title", "status": "open",
             "progress": {"text": "3/5"}}, "queue": ["q-1"], "usage": {"total": {"total": 1500000}, "recent": {"total": 3200}}}]})";
        constexpr StringView kEntries = R"([
            {"id": "a-one", "title": "Fix the board", "area": "engine", "status": "open", "priority": "P1", "filedBy": "Person", "inbox": true, "version": 3,
             "tags": ["ui"], "body": "The board is wrong", "statusNote": "waiting", "context": {"node": "Root/Ball"},
             "blockedBy": [{"id": "b-two", "status": "open", "title": "Second"}], "blocks": [{"id": "c-three", "status": "open", "title": "Third"}]},
            {"id": "b-two", "title": "Second", "area": "engine", "status": "open", "version": 1}
        ])";
        constexpr StringView kEvents = R"([{"at": "2026-12-15T10:00:00+00:00", "actor": "ann", "kind": "update", "text": "changed"}])";
        constexpr int kSettleFrames = 6;

        Path TodoPanelFile() {
            return Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "TodoPanel.xml";
        }

        bool IsKnownCommand(StringView name) {
            return FindEditorCommand(name) != nullptr;
        }

        double FakeNow() {
            return 100.0;
        }

        /// The shipped asset's own text of every binding, condition and command, found by walking its tree
        struct AssetUses {
            Vector<String> conditions;
            Vector<String> texts;
            Vector<String> bools;
            Vector<String> lists;
            Vector<String> commands;
            /// The row fields of one table, each with the kind it is read as
            struct Table {
                String source;
                Vector<String> rowTexts;
                Vector<String> rowBools;
            };
            Vector<Table> tables;
        };

        void AddIfSet(Vector<String>& to, const String& text) {
            if (!text.empty()) {
                to.push_back(text);
            }
        }

        void Collect(const Vector<IntrusivePtr<PanelElement>>& elements, AssetUses& uses) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                AddIfSet(uses.conditions, element->visible);
                if (const PanelText* text = element->Cast<PanelText>()) {
                    AddIfSet(uses.texts, text->bind);
                } else if (const PanelTab* tab = element->Cast<PanelTab>()) {
                    AddIfSet(uses.bools, tab->selectedBind);
                    AddIfSet(uses.bools, tab->selectRequestBind);
                } else if (const PanelInput* input = element->Cast<PanelInput>()) {
                    AddIfSet(uses.texts, input->bind);
                    AddIfSet(uses.conditions, input->enableWhen);
                    AddIfSet(uses.commands, input->submitCommand);
                } else if (const PanelCheckbox* checkbox = element->Cast<PanelCheckbox>()) {
                    AddIfSet(uses.bools, checkbox->bind);
                } else if (const PanelCombo* combo = element->Cast<PanelCombo>()) {
                    AddIfSet(uses.texts, combo->bind);
                    AddIfSet(uses.lists, combo->items);
                    AddIfSet(uses.conditions, combo->enableWhen);
                } else if (const PanelButton* button = element->Cast<PanelButton>()) {
                    AddIfSet(uses.conditions, button->enableWhen);
                    AddIfSet(uses.commands, button->command);
                } else if (const PanelTable* table = element->Cast<PanelTable>()) {
                    AddIfSet(uses.lists, table->source);
                    AssetUses::Table& use = uses.tables.emplace_back();
                    use.source = table->source;
                    for (const PanelColumn& column : table->columns) {
                        AddIfSet(use.rowTexts, column.field);
                        AddIfSet(use.rowTexts, column.argument);
                        AddIfSet(use.rowTexts, column.styleField);
                        AddIfSet(use.rowTexts, column.tooltipField);
                        AddIfSet(use.rowBools, column.enableField);
                        AddIfSet(use.rowBools, column.selectedField);
                        AddIfSet(uses.commands, column.command);
                    }
                }
                Collect(element->elements, uses);
            }
        }

        const PanelElement* FindElement(const Vector<IntrusivePtr<PanelElement>>& elements, StringView id) {
            for (const IntrusivePtr<PanelElement>& element : elements) {
                if (element->id == id) {
                    return element.Get();
                }
                if (const PanelElement* inner = FindElement(element->elements, id)) {
                    return inner;
                }
            }
            return nullptr;
        }

        /// A panel whose view the shipped asset reads: signed in, areas known and one entry waiting, so every row field exists
        class TodoPanelAssetTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                TodoSession::DestroyInstance();
                auto store = MakeUnique<TodoFakeTransport>();
                store->SetAreas(String(kAreas));
                store->SetTags("[]");
                store->SetEntries(String(kEntries));
                store->SetEvents(String(kEvents));
                _store = store.get();
                TodoSession::GetInstance().SetTransport(std::move(store));
                _editorDirectory.Set(_folder.PathOf("editor").c_str());
                _hostHandle = SceneEditorHostRegistry::GetInstance().Register(_host);

                TodoLogin login;
                login.url = String(kAddress);
                login.token = TodoSecret(String(kTodoTestToken));
                login.name = "Person";
                ASSERT_TRUE(WriteTodoLogin(User(), login).has_value());

                const FunctionRef<bool(StringView)> knownCommand(IsKnownCommand);
                const FunctionRef<bool(StringView)> knownModel(IsKnownPanelModel);
                PanelValidationContext context;
                context.isKnownCommand = knownCommand;
                context.isKnownModel = knownModel;
                _loaded = LoadPanelAsset(ReadFile(TodoPanelFile()), context);
            }

            void TearDown() override {
                _handle.Reset();
                _entriesHandle.Reset();
                _workersHandle.Reset();
                _workers.Reset();
                _entries.Reset();
                _model.Reset();
                _hostHandle.Reset();
                TodoSession::DestroyInstance();
            }

            Path User() const {
                return Path(_folder.PathOf("user"));
            }

            IntrusivePtr<TodoPanelModel> MakeModel() {
                auto model = New<TodoPanelModel>();
                model->SetUserDirectory(User());
                model->SetHistory(&_history);
                model->SetClock(&FakeNow);
                model->Initialize();
                return model;
            }

            IntrusivePtr<TodoEntriesModel> MakeEntriesModel() {
                auto model = New<TodoEntriesModel>();
                model->SetClock(&FakeNow);
                model->SetChangedFile(Path(_folder.PathOf("changed.json")));
                model->Initialize();
                return model;
            }

            IntrusivePtr<TodoWorkersModel> MakeWorkersModel() {
                auto model = New<TodoWorkersModel>();
                model->SetClock(&FakeNow);
                model->SetChangedFile(Path(_folder.PathOf("changed.json")));
                auto source = MakeUnique<FakeTodoWorkersSource>();
                _workersSource = source.get();
                model->SetSource(std::move(source));
                model->Initialize();
                return model;
            }

            void UpdateBoth() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    _model->Update();
                    _entries->Update();
                    if (_workers != nullptr) {
                        _workers->Update();
                    }
                }
            }

            void OpenWithAWaitingEntry() {
                _model = MakeModel();
                _entries = MakeEntriesModel();
                _model->OnOpenChanged(true);
                _entries->OnOpenChanged(true);
                UpdateBoth();
                // The card and its history are what the Entries tab binds to; the store goes offline only after they are read
                const PoolString select = EditorCommandIds::kTodoEntriesSelect;
                ASSERT_TRUE(_entries->RunCommand(select.ToStringView(), "a-one"));
                UpdateBoth();
                ASSERT_TRUE(_entries->GetView().hasCard);
                ASSERT_EQ(_entries->GetView().history.size(), 1U);
                _store->SetOffline(true);
                TodoPanelView& view = const_cast<TodoPanelView&>(_model->GetView());
                view.title = "A waiting entry";
                const PoolString send = EditorCommandIds::kTodoSend;
                ASSERT_TRUE(_model->RunCommand(send.ToStringView(), {}));
                UpdateBoth();
                ASSERT_EQ(_model->GetView().pending.size(), 1U);
                TodoPanelModel* model = _model.Get();
                _handle = _sources.Register(String(kSource), [model] { return model->GetObject(); });
                TodoEntriesModel* entries = _entries.Get();
                _entriesHandle = _sources.Register(String(kEntriesSource), [entries] { return entries->GetObject(); });
                ASSERT_NO_FATAL_FAILURE(OpenWorkers());
            }

            /// The Workers tab shown and read once, so the table has a row
            void OpenWorkers() {
                _workers = MakeWorkersModel();
                _workers->OnOpenChanged(true);
                const_cast<TodoWorkersView&>(_workers->GetView()).shown = true;
                UpdateBoth();
                _workersSource->Finish(kWorkers);
                UpdateBoth();
                ASSERT_EQ(_workers->GetView().rows.size(), 1U);
                TodoWorkersModel* workers = _workers.Get();
                _workersHandle = _sources.Register(String(kWorkersSource), [workers] { return workers->GetObject(); });
            }

            TestTempFolder _folder{"BagiTodoPanelAssetTest"};
            ScopedEditorVariable _editorDirectory;
            TodoFakeTransport* _store = nullptr;
            LogHistory _history{16};
            ProbeSceneEditorHost _host;
            SceneEditorHostHandle _hostHandle;
            PanelLoadResult _loaded;
            IntrusivePtr<TodoPanelModel> _model;
            IntrusivePtr<TodoEntriesModel> _entries;
            IntrusivePtr<TodoWorkersModel> _workers;
            FakeTodoWorkersSource* _workersSource = nullptr;
            PanelDataSources _sources;
            PanelSourceHandle _handle;
            PanelSourceHandle _entriesHandle;
            PanelSourceHandle _workersHandle;
            PanelBindingReader _reader;
        };

    }  // namespace

    TEST_F(TodoPanelAssetTest, TheShippedAssetLoadsWithNoIssueAndIsTheTabForTheNewEntryForm) {
        ASSERT_TRUE(_loaded.asset);
        for (const PanelIssue& issue : _loaded.issues) {
            ADD_FAILURE() << issue.where.c_str() << ": " << issue.message.c_str();
        }
        EXPECT_EQ(_loaded.asset->id, "Todo");
        EXPECT_EQ(_loaded.asset->command, "view.todo");
        EXPECT_FALSE(_loaded.asset->open) << "hidden at start";
        EXPECT_EQ(_loaded.asset->titleBind, "todo.windowTitle");
    }

    /// A wrong field name in an asset is only a `?` on the screen, which no load check finds
    TEST_F(TodoPanelAssetTest, EveryBindingOfTheAssetReadsAFieldOfTheView) {
        ASSERT_TRUE(_loaded.asset);
        OpenWithAWaitingEntry();
        AssetUses uses;
        AddIfSet(uses.texts, _loaded.asset->titleBind);
        Collect(_loaded.asset->elements, uses);
        ASSERT_FALSE(uses.conditions.empty());
        ASSERT_FALSE(uses.texts.empty());
        ASSERT_FALSE(uses.tables.empty());

        String scratch;
        StringView text;
        bool flag = false;
        double number = 0.0;
        for (const String& condition : uses.conditions) {
            const auto parsed = ParsePanelCondition(condition);
            ASSERT_TRUE(parsed.has_value()) << condition.c_str();
            for (const Vector<PanelConditionTerm>& alternative : parsed->alternatives) {
                for (const PanelConditionTerm& term : alternative) {
                    if (term.compare == PanelCompare::Truth) {
                        EXPECT_EQ(_reader.ReadBool(_sources, term.binding, flag), PanelReadStatus::Ok) << condition.c_str();
                    } else if (term.numeric) {
                        EXPECT_EQ(_reader.ReadNumber(_sources, term.binding, number), PanelReadStatus::Ok) << condition.c_str();
                    } else {
                        EXPECT_EQ(_reader.ReadText(_sources, term.binding, scratch, text), PanelReadStatus::Ok) << condition.c_str();
                    }
                }
            }
        }
        for (const String& bind : uses.texts) {
            const auto binding = ParseBinding(bind);
            ASSERT_TRUE(binding.has_value()) << bind.c_str();
            EXPECT_EQ(_reader.ReadText(_sources, *binding, scratch, text), PanelReadStatus::Ok) << bind.c_str();
        }
        for (const String& bind : uses.bools) {
            const auto binding = ParseBinding(bind);
            ASSERT_TRUE(binding.has_value()) << bind.c_str();
            EXPECT_EQ(_reader.ReadBool(_sources, *binding, flag), PanelReadStatus::Ok) << bind.c_str();
        }
        size_t count = 0;
        for (const String& source : uses.lists) {
            const auto list = ParseBinding(source);
            ASSERT_TRUE(list.has_value()) << source.c_str();
            EXPECT_EQ(_reader.ListCount(_sources, *list, count), PanelReadStatus::Ok) << source.c_str();
        }
        for (const AssetUses::Table& table : uses.tables) {
            const auto list = ParseBinding(table.source);
            ASSERT_TRUE(list.has_value()) << table.source.c_str();
            ASSERT_EQ(_reader.ListCount(_sources, *list, count), PanelReadStatus::Ok) << table.source.c_str();
            ASSERT_GE(count, 1U) << table.source.c_str() << " has no row, so its fields are not read";
            for (const String& field : table.rowTexts) {
                EXPECT_EQ(_reader.ReadRowText(_sources, *list, 0, field, scratch, text), PanelReadStatus::Ok) << table.source.c_str() << " " << field.c_str();
            }
            for (const String& field : table.rowBools) {
                EXPECT_EQ(_reader.ReadRowBool(_sources, *list, 0, field, flag), PanelReadStatus::Ok) << table.source.c_str() << " " << field.c_str();
            }
        }
    }

    TEST_F(TodoPanelAssetTest, EveryCommandOfTheAssetIsARowOfTheTableAndKnownToTheModel) {
        ASSERT_TRUE(_loaded.asset);
        AssetUses uses;
        Collect(_loaded.asset->elements, uses);
        ASSERT_FALSE(uses.commands.empty());
        AddIfSet(uses.commands, _loaded.asset->command);

        // A closed model answers true for what it owns and does nothing, so no command here signs in or sends
        const IntrusivePtr<TodoPanelModel> closed = MakeModel();
        const IntrusivePtr<TodoEntriesModel> closedEntries = MakeEntriesModel();
        const IntrusivePtr<TodoWorkersModel> closedWorkers = MakeWorkersModel();
        for (const String& command : uses.commands) {
            EXPECT_NE(FindEditorCommand(command), nullptr) << command.c_str();
            if (command != _loaded.asset->command) {
                EXPECT_TRUE(closed->RunCommand(command, {}) || closedEntries->RunCommand(command, {}) || closedWorkers->RunCommand(command, {})) << command.c_str();
            }
        }
    }

    TEST_F(TodoPanelAssetTest, TheEntriesCommandsAreOnlyTheEntriesModelsAndTheTabsRefreshIsTheFormsOwn) {
        ASSERT_TRUE(_loaded.asset);
        const IntrusivePtr<TodoPanelModel> form = MakeModel();
        const IntrusivePtr<TodoEntriesModel> entries = MakeEntriesModel();
        for (const StringView command : {StringView("todo.entries.select"), StringView("todo.entries.clearFilters"), StringView("todo.entries.openDashboard"), StringView("todo.entries.startAgent")}) {
            EXPECT_NE(FindEditorCommand(command), nullptr) << command.data();
            EXPECT_FALSE(form->RunCommand(command, {})) << command.data();
            EXPECT_TRUE(entries->RunCommand(command, {})) << command.data();
        }
        const PoolString refresh = EditorCommandIds::kTodoRefresh;
        EXPECT_FALSE(entries->RunCommand(refresh.ToStringView(), {}));
        EXPECT_TRUE(form->RunCommand(refresh.ToStringView(), {}));
    }

    TEST_F(TodoPanelAssetTest, BothTabsOfferSignInAndOnlyTheFormsModelAnswersIt) {
        ASSERT_TRUE(_loaded.asset);
        AssetUses uses;
        Collect(_loaded.asset->elements, uses);
        const IntrusivePtr<TodoPanelModel> form = MakeModel();
        const IntrusivePtr<TodoEntriesModel> entries = MakeEntriesModel();
        for (const PoolString command : {PoolString(EditorCommandIds::kTodoSignIn), PoolString(EditorCommandIds::kTodoSignInCancel)}) {
            size_t timesUsed = 0;
            for (const String& used : uses.commands) {
                timesUsed += used == command.ToStringView() ? 1 : 0;
            }
            EXPECT_GE(timesUsed, 2U) << command.ToStringView().data() << ": a button in the New entry tab and one in Entries";
            EXPECT_TRUE(form->RunCommand(command.ToStringView(), {}));
            EXPECT_FALSE(entries->RunCommand(command.ToStringView(), {}));
        }
    }

    TEST_F(TodoPanelAssetTest, SigningInIsOneButtonAndTheAddressIsInAClosedAdvancedSectionOfBothTabs) {
        ASSERT_TRUE(_loaded.asset);
        AssetUses uses;
        Collect(_loaded.asset->elements, uses);
        for (const String& used : uses.commands) {
            EXPECT_NE(used, "todo.importLogin");
        }
        EXPECT_EQ(FindElement(_loaded.asset->elements, "importLogin"), nullptr);
        EXPECT_EQ(FindElement(_loaded.asset->elements, "eImportLogin"), nullptr);

        const auto expectAdvanced = [&](StringView section, StringView input) {
            const PanelElement* element = FindElement(_loaded.asset->elements, section);
            ASSERT_NE(element, nullptr) << section.data();
            const PanelSection* advanced = element->Cast<PanelSection>();
            ASSERT_NE(advanced, nullptr) << section.data();
            EXPECT_EQ(advanced->title, "Advanced");
            EXPECT_FALSE(advanced->defaultOpen);
            EXPECT_EQ(advanced->visible, "todo.showSignIn");
            ASSERT_EQ(advanced->elements.size(), 1U);
            EXPECT_EQ(advanced->elements[0]->id, input) << "the address is the section's content, and a lone field outside it would be a second way in";
            EXPECT_NE(advanced->elements[0]->Cast<PanelInput>(), nullptr);
        };
        expectAdvanced("advanced", "loginAddress");
        expectAdvanced("eAdvanced", "eLoginAddress");
    }

    TEST_F(TodoPanelAssetTest, TheDashboardButtonIsDrawnOnlyWhileSignedIn) {
        ASSERT_TRUE(_loaded.asset);
        const PanelElement* element = FindElement(_loaded.asset->elements, "eDashboard");
        ASSERT_NE(element, nullptr);
        EXPECT_EQ(element->visible, "!todo.showSignIn");
    }

    TEST_F(TodoPanelAssetTest, TheTabsFollowTheirSourcesAndTheFormsModelComesFirst) {
        ASSERT_TRUE(_loaded.asset);
        ASSERT_EQ(_loaded.asset->sources.size(), 3U);
        EXPECT_EQ(_loaded.asset->sources[0].name, kSource);
        EXPECT_EQ(_loaded.asset->sources[1].name, kEntriesSource) << "the form's model comes first: a waiting entry takes the frame's one request";
        EXPECT_EQ(_loaded.asset->sources[2].name, kWorkersSource);
        ASSERT_EQ(_loaded.asset->elements.size(), 1U);
        const Vector<IntrusivePtr<PanelElement>>& tabs = _loaded.asset->elements[0]->elements;
        ASSERT_EQ(tabs.size(), 3U);
        EXPECT_EQ(tabs[0]->id, "newEntry");
        EXPECT_EQ(tabs[1]->id, "entriesTab");
        EXPECT_EQ(tabs[2]->id, "workersTab");
    }

    TEST_F(TodoPanelAssetTest, StartAgentIsAButtonOfTheCardAndOnlyTheNewEntryTabAsksToBeSelected) {
        ASSERT_TRUE(_loaded.asset);
        const PanelButton* button = [&]() -> const PanelButton* {
            const PanelElement* element = FindElement(_loaded.asset->elements, "eStartAgent");
            return element != nullptr ? element->Cast<PanelButton>() : nullptr;
        }();
        ASSERT_NE(button, nullptr);
        EXPECT_EQ(button->command, "todo.entries.startAgent");
        EXPECT_TRUE(button->argument.empty()) << "the command acts on the selected entry";
        EXPECT_EQ(button->visible, "entries.hasCard");

        const Vector<IntrusivePtr<PanelElement>>& tabs = _loaded.asset->elements[0]->elements;
        ASSERT_EQ(tabs.size(), 3U);
        EXPECT_EQ(tabs[0]->Cast<PanelTab>()->selectRequestBind, "todo.selectNewEntryTab");
        EXPECT_TRUE(tabs[1]->Cast<PanelTab>()->selectRequestBind.empty());
        EXPECT_TRUE(tabs[2]->Cast<PanelTab>()->selectRequestBind.empty());
    }

    TEST_F(TodoPanelAssetTest, TheWorkersTabIsHiddenWithoutAScriptAndOnlyItWritesTheShownFlag) {
        ASSERT_TRUE(_loaded.asset);
        ASSERT_NO_FATAL_FAILURE(OpenWithAWaitingEntry());
        const PanelTab* tab = _loaded.asset->elements[0]->elements[2]->Cast<PanelTab>();
        ASSERT_NE(tab, nullptr);
        EXPECT_EQ(tab->visible, "workers.available");
        EXPECT_EQ(tab->selectedBind, "workers.shown");
        EXPECT_TRUE(_workers->GetView().available);
        _workersSource->available = false;
        _workers->Update();
        EXPECT_FALSE(_workers->GetView().available);
        for (const auto& other : {_loaded.asset->elements[0]->elements[0], _loaded.asset->elements[0]->elements[1]}) {
            EXPECT_TRUE(other->Cast<PanelTab>()->selectedBind.empty());
        }
    }

}  // namespace BECore::Tests
