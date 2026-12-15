#include <BECore/File/File.h>
#include <BECore/Logger/LogHistory.h>
#include <BECore/RefCounted/New.h>
#include <BECore/SceneEditorHostProbe.h>
#include <BECore/ScopedEditorVariable.h>
#include <BECore/TodoFakeTransport.h>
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
#include <Widgets/Todo/TodoLogin.h>
#include <Widgets/Todo/TodoPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kAddress = "https://todo.example.org";
        constexpr StringView kAreas = R"([{"id": "engine", "title": "Engine"}])";
        constexpr StringView kSource = "todo";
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
            /// The row fields of the table that binds `todo.pending`, each with the kind it is read as
            Vector<String> rowTexts;
            Vector<String> rowBools;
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
                } else if (const PanelInput* input = element->Cast<PanelInput>()) {
                    AddIfSet(uses.texts, input->bind);
                    AddIfSet(uses.conditions, input->enableWhen);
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
                    for (const PanelColumn& column : table->columns) {
                        AddIfSet(uses.rowTexts, column.field);
                        AddIfSet(uses.rowTexts, column.argument);
                        AddIfSet(uses.rowTexts, column.styleField);
                        AddIfSet(uses.rowTexts, column.tooltipField);
                        AddIfSet(uses.rowBools, column.enableField);
                        AddIfSet(uses.commands, column.command);
                    }
                }
                Collect(element->elements, uses);
            }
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

            void OpenWithAWaitingEntry() {
                _model = MakeModel();
                _model->OnOpenChanged(true);
                for (int i = 0; i < kSettleFrames; ++i) {
                    _model->Update();
                }
                _store->SetOffline(true);
                TodoPanelView& view = const_cast<TodoPanelView&>(_model->GetView());
                view.title = "A waiting entry";
                const PoolString send = EditorCommandIds::kTodoSend;
                ASSERT_TRUE(_model->RunCommand(send.ToStringView(), {}));
                for (int i = 0; i < kSettleFrames; ++i) {
                    _model->Update();
                }
                ASSERT_EQ(_model->GetView().pending.size(), 1U);
                TodoPanelModel* model = _model.Get();
                _handle = _sources.Register(String(kSource), [model] { return model->GetObject(); });
            }

            TestTempFolder _folder{"BagiTodoPanelAssetTest"};
            ScopedEditorVariable _editorDirectory;
            TodoFakeTransport* _store = nullptr;
            LogHistory _history{16};
            ProbeSceneEditorHost _host;
            SceneEditorHostHandle _hostHandle;
            PanelLoadResult _loaded;
            IntrusivePtr<TodoPanelModel> _model;
            PanelDataSources _sources;
            PanelSourceHandle _handle;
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
        ASSERT_FALSE(uses.rowTexts.empty());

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
            if (source == "todo.pending") {
                ASSERT_EQ(count, 1U);
                for (const String& field : uses.rowTexts) {
                    EXPECT_EQ(_reader.ReadRowText(_sources, *list, 0, field, scratch, text), PanelReadStatus::Ok) << field.c_str();
                }
                for (const String& field : uses.rowBools) {
                    EXPECT_EQ(_reader.ReadRowBool(_sources, *list, 0, field, flag), PanelReadStatus::Ok) << field.c_str();
                }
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
        for (const String& command : uses.commands) {
            EXPECT_NE(FindEditorCommand(command), nullptr) << command.c_str();
            if (command != _loaded.asset->command) {
                EXPECT_TRUE(closed->RunCommand(command, {})) << command.c_str();
            }
        }
    }

}  // namespace BECore::Tests
