#include <Apps/AppEditorTools.h>
#include <Apps/AppManager.h>
#include <BECore/AppControlTest.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ImGuiItemIndex.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/TestAppDocument.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Events/SubscriptionHolder.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/AppDocumentsModel.h>
#include <Widgets/AppPanel/AppCommandRunner.h>
#include <Widgets/AppPanel/AppEditorCommands.h>
#include <Widgets/EditorLayout/CommandFilter.h>
#include <Widgets/EditorLayout/CommandPalette.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/EditorLayout/EditorLayoutKind.h>
#include <Widgets/EditorLayout/PhoneWindowPlacement.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <gtest/gtest.h>
#include <imgui.h>
#include <imgui_internal.h>

namespace BECore::Tests {

    namespace {

        constexpr ImVec2 kDisplaySize{1280.0f, 720.0f};
        constexpr float kFrameSeconds = 1.0f / 60.0f;
        constexpr int kSettleFrames = 4;
        constexpr const char* kHostName = "##Host";
        constexpr StringView kDeal = "fakecontrollable.deal";

        AppToolCommand CommandSaying(StringView name, StringView said, int& runs) {
            AppToolCommand command;
            command.name = name;
            command.run = [text = String(said), &runs](JsonView, JsonWriter& result) -> std::expected<void, ControlError> {
                ++runs;
                result.Value(StringView(text.data(), text.size()));
                return {};
            };
            return command;
        }

        /// A game whose prefix is that of editor commands
        class EditorNamedGame : public IApp {
        public:
            PoolString GetName() const override {
                return "Play"_intern;
            }

            PoolString GetSceneName() const override {
                return PoolString();
            }

            void RegisterEditorTools(AppEditorTools& tools) override {
                tools.AddCommand(CommandSaying("pause", "paused", runs));
            }

            int runs = 0;
        };

        class ToastRecorder : public SubscriptionHolder {
        public:
            ToastRecorder() {
                Subscribe<EditorToastEvent, &ToastRecorder::OnToast>(this);
            }

            Vector<String> toasts;

        private:
            void OnToast(const EditorToastEvent& event) {
                toasts.push_back(Format("{}: {}", event.level == ToastLevel::Error ? "error" : "success", event.text));
            }
        };

        class AppEditorCommandsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                AppManager::GetInstance().Initialize();
                SwitchTo("FakePlain"_intern);
                _runner.SetTools(&Tools());
                _runner.Connect();
            }

            void TearDown() override {
                AppManager::GetInstance().Shutdown();
                AppDocuments::DestroyInstance();
            }

            /// A document of the kind @p kind, which declares the command `add`
            static TestAppDocument* AddDocument(PoolString kind) {
                IntrusivePtr<TestAppDocument> document = New<TestAppDocument>(kind);
                TestAppDocument* const added = document.Get();
                added->files[String("first")] = 1;
                EXPECT_TRUE(AppDocuments::GetInstance().Add(std::move(document)));
                return added;
            }

            static void SwitchTo(PoolString game) {
                AppManager::GetInstance().SwitchTo(game);
            }

            static AppEditorTools& Tools() {
                return AppManager::GetInstance().GetEditorTools();
            }

            /// Makes the fake game active with @p hook as its RegisterEditorTools()
            static void ActivateFake(MoveOnlyFunction<void(AppEditorTools&)> hook) {
                SwitchTo("FakePlain"_intern);
                for (const IntrusivePtr<IApp>& game : AppManager::GetInstance().GetAll()) {
                    if (auto* fake = game->Cast<FakeControllableGame>()) {
                        fake->editorTools = std::move(hook);
                    }
                }
                SwitchTo("FakeControllable"_intern);
            }

            const EditorCommand* FindRow(StringView id) {
                for (const EditorCommand& command : _commands.GetCommands()) {
                    if (command.id.ToStringView() == id) {
                        return &command;
                    }
                }
                return nullptr;
            }

            AppEditorCommands _commands;
            AppCommandRunner _runner;
            ToastRecorder _toasts;
        };

        /// What the hidden `Dialogs` host of the Documents dialog does with a command
        class DocumentCommandForwarder : public SubscriptionHolder {
        public:
            explicit DocumentCommandForwarder(AppDocumentsModel& model) : _model(model) {
                Subscribe<EditorCommandEvent, &DocumentCommandForwarder::OnCommand>(this);
            }

        private:
            void OnCommand(const EditorCommandEvent& event) {
                _model.RunCommand(event.commandId.ToStringView(), StringView(event.argument));
            }

            AppDocumentsModel& _model;
        };

        /// The runner's form in an ImGui context with no backend
        class AppCommandRunnerFormTest : public AppEditorCommandsTest {
        protected:
            void SetUp() override {
                AppEditorCommandsTest::SetUp();
                ImGui::CreateContext();
                ImGuiIO& io = ImGui::GetIO();
                io.DisplaySize = kDisplaySize;
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
                _index.Arm(*ImGui::GetCurrentContext());
            }

            void TearDown() override {
                SetActiveEditorLayout(EditorLayoutKind::Desktop);
                _index.Disarm();
                ImGui::DestroyContext();
                AppEditorCommandsTest::TearDown();
            }

            void Frame() {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                if (ImGui::Begin(kHostName)) {
                    _runner.Draw();
                }
                ImGui::End();
                ImGui::Render();
            }

            void Settle() {
                for (int i = 0; i < kSettleFrames; ++i) {
                    Frame();
                }
            }

            static bool IsFormOpen() {
                return !ImGui::GetCurrentContext()->OpenPopupStack.empty();
            }

            /// Clicks the item whose label ends with @p text
            void Click(StringView text) {
                const ImGuiItemRecord* found = nullptr;
                for (const ImGuiItemRecord& item : _index.Items()) {
                    if (item.visible && StringView(item.label.data(), item.label.size()).ends_with(text)) {
                        found = &item;
                    }
                }
                ASSERT_NE(found, nullptr) << String(text).c_str();
                ImGuiIO& io = ImGui::GetIO();
                io.AddMousePosEvent(found->CenterX(), found->CenterY());
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
                Frame();
                io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                Frame();
            }

            /// A command with one optional switch; _arguments is what its last run got
            void ActivateShout() {
                ActivateFake([this](AppEditorTools& tools) {
                    AppToolCommand shout;
                    shout.name = "shout";
                    shout.params = {{"loud", AppCommandParamType::Boolean, false, ""}};
                    shout.run = [this](JsonView arguments, JsonWriter& result) -> std::expected<void, ControlError> {
                        _arguments.push_back(String(arguments.Raw()));
                        result.Null();
                        return {};
                    };
                    tools.AddCommand(std::move(shout));
                });
                EditorCommandEvent::Emit("fakecontrollable.shout"_intern);
                Settle();
            }

            ImGuiItemIndex _index;
            Vector<String> _arguments;
        };

    }  // namespace

    TEST_F(AppEditorCommandsTest, WithNoGameCommandTheListIsTheEditorsTable) {
        _commands.Sync(&Tools());

        EXPECT_EQ(_commands.GetCommands().data(), GetEditorCommands().data());
        EXPECT_EQ(_commands.GetCommands().size(), GetEditorCommands().size());

        _commands.Sync(nullptr);
        EXPECT_EQ(_commands.GetCommands().data(), GetEditorCommands().data());
    }

    TEST_F(AppEditorCommandsTest, AGameCommandIsARowAfterTheTableThatThePaletteFinds) {
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) {
            AppToolCommand deal = CommandSaying("deal", "dealt", runs);
            deal.title = "Deal a wall";
            tools.AddCommand(std::move(deal));
        });

        _commands.Sync(&Tools());

        ASSERT_EQ(_commands.GetCommands().size(), GetEditorCommands().size() + 1);
        const EditorCommand& row = _commands.GetCommands().back();
        EXPECT_EQ(row.id.ToStringView(), kDeal);
        EXPECT_EQ(row.title, "FakeControllable: Deal a wall");
        EXPECT_FALSE(row.defaultChord.has_value());
        EXPECT_FALSE(row.rebindable);
        EXPECT_EQ(row.category, EditorCommandCategory::App);
        EXPECT_FALSE(row.inMenu);
        const Vector<const EditorCommand*> matches = FilterCommands("deal a wall", _commands.GetCommands());
        ASSERT_FALSE(matches.empty());
        EXPECT_EQ(matches.front(), &row);
    }

    TEST_F(AppEditorCommandsTest, AWorkspaceOfTheAppIsARowBeforeTheGamesUntilItIsGone) {
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) { tools.AddCommand(CommandSaying("deal", "dealt", runs)); });
        _commands.Sync(&Tools());
        const uint64_t before = _commands.GetVersion();

        const WorkspaceId lab("Lab"_intern);
        _commands.SetWorkspaces({&lab, 1});
        _commands.Sync(&Tools());

        EXPECT_GT(_commands.GetVersion(), before);
        const EditorCommand& row = Require(FindRow("workspace.app.Lab"));
        EXPECT_EQ(row.title, "Workspace: Lab");
        EXPECT_EQ(row.category, EditorCommandCategory::View);
        EXPECT_FALSE(row.defaultChord.has_value());
        EXPECT_FALSE(row.rebindable);
        EXPECT_FALSE(row.inMenu);
        EXPECT_EQ(Require(FindRow(kDeal)).category, EditorCommandCategory::App);
        const Vector<const EditorCommand*> matches = FilterCommands("workspace: lab", _commands.GetCommands());
        ASSERT_FALSE(matches.empty());
        EXPECT_EQ(matches.front(), &row);

        _commands.SetWorkspaces({});
        _commands.Sync(&Tools());
        EXPECT_EQ(FindRow("workspace.app.Lab"), nullptr);
        EXPECT_NE(FindRow(kDeal), nullptr);
    }

    TEST_F(AppEditorCommandsTest, ASwitchOfTheGameTakesItsRowsAwayAndMovesTheVersion) {
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) { tools.AddCommand(CommandSaying("deal", "dealt", runs)); });
        _commands.Sync(&Tools());
        const uint64_t withGame = _commands.GetVersion();
        _commands.Sync(&Tools());
        EXPECT_EQ(_commands.GetVersion(), withGame);

        SwitchTo("FakePlain"_intern);
        _commands.Sync(&Tools());

        EXPECT_GT(_commands.GetVersion(), withGame);
        EXPECT_EQ(_commands.GetCommands().data(), GetEditorCommands().data());
    }

    TEST_F(AppEditorCommandsTest, EveryRowKeepsItsTitleWhenThereAreMany) {
        constexpr int kMany = 64;
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) {
            for (int i = 0; i < kMany; ++i) {
                const String name = Format("c{}", i);
                tools.AddCommand(CommandSaying(StringView(name.data(), name.size()), "", runs));
            }
        });

        _commands.Sync(&Tools());

        for (int i = 0; i < kMany; ++i) {
            const String id = Format("fakecontrollable.c{}", i);
            const EditorCommand& row = Require(FindRow(StringView(id.data(), id.size())));
            EXPECT_EQ(String(row.title), Format("FakeControllable: c{}", i));
        }
    }

    TEST_F(AppEditorCommandsTest, AMethodThatReadsLikeAnEditorCommandGetsNoRowAndIsNotRun) {
        ControlService service;
        AppEditorTools tools;
        EditorNamedGame game;
        tools.Activate(game, service);
        _runner.SetTools(&tools);

        _commands.Sync(&tools);
        EditorCommandEvent::Emit(EditorCommandIds::kPlayPause);

        EXPECT_EQ(_commands.GetCommands().data(), GetEditorCommands().data());
        EXPECT_EQ(game.runs, 0);
        tools.Clear();
    }

    TEST_F(AppEditorCommandsTest, ACommandWithNoParametersRunsFromItsEventAndTellsTheResult) {
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) { tools.AddCommand(CommandSaying("deal", "dealt", runs)); });

        EditorCommandEvent::Emit(PoolString::Intern(kDeal));
        EditorCommandEvent::Emit(EditorCommandIds::kViewResetLayout);

        EXPECT_EQ(runs, 1);
        EXPECT_EQ(_toasts.toasts, (Vector<String>{"success: deal: \"dealt\""}));
    }

    TEST_F(AppEditorCommandsTest, AFailureAndAMissingResultAreErrorToasts) {
        ActivateFake([](AppEditorTools& tools) {
            AppToolCommand failing;
            failing.name = "failing";
            failing.run = [](JsonView, JsonWriter&) -> std::expected<void, ControlError> { return std::unexpected(MakeControlError("no_wall", "there is no wall")); };
            tools.AddCommand(std::move(failing));
            AppToolCommand silent;
            silent.name = "silent";
            silent.run = [](JsonView, JsonWriter&) -> std::expected<void, ControlError> { return {}; };
            tools.AddCommand(std::move(silent));
        });

        EditorCommandEvent::Emit("fakecontrollable.failing"_intern);
        EditorCommandEvent::Emit("fakecontrollable.silent"_intern);

        EXPECT_EQ(_toasts.toasts, (Vector<String>{"error: failing: there is no wall", "error: silent: the command did not write exactly one value"}));
    }

    TEST_F(AppEditorCommandsTest, ACommandMaySwitchTheGameInsideItsCall) {
        ActivateFake([](AppEditorTools& tools) {
            AppToolCommand leave;
            leave.name = "leave";
            leave.run = [](JsonView, JsonWriter& result) -> std::expected<void, ControlError> {
                AppManager::GetInstance().SwitchTo("FakePlain"_intern);
                result.Null();
                return {};
            };
            tools.AddCommand(std::move(leave));
        });

        EditorCommandEvent::Emit("fakecontrollable.leave"_intern);

        EXPECT_TRUE(Tools().GetCommands().empty());
        EXPECT_EQ(_toasts.toasts, (Vector<String>{"success: leave: done"}));
    }

    TEST_F(AppCommandRunnerFormTest, ACommandWithParametersRunsOnlyFromItsFormWithWhatWasEntered) {
        ActivateShout();
        ASSERT_TRUE(IsFormOpen());
        EXPECT_TRUE(_arguments.empty());

        ASSERT_NO_FATAL_FAILURE(Click("loud"));
        ASSERT_NO_FATAL_FAILURE(Click(" Run"));

        EXPECT_FALSE(IsFormOpen());
        EXPECT_EQ(_arguments, (Vector<String>{R"({"loud":true})"}));
    }

    TEST_F(AppCommandRunnerFormTest, TheFormIsInsideTheWorkAreaOfAPhone) {
        constexpr ImVec2 kPhoneDisplay{360.0f, 640.0f};
        ImGui::GetIO().DisplaySize = kPhoneDisplay;
        SetActiveEditorLayout(EditorLayoutKind::Phone);
        ActivateShout();
        ASSERT_TRUE(IsFormOpen());

        const ImGuiWindow* const form = ImGui::GetCurrentContext()->OpenPopupStack[0].Window;
        ASSERT_NE(form, nullptr);
        const float margin = ImGui::GetFontSize() * kPhonePopupMarginEm;
        EXPECT_GE(form->Pos.x, margin - 1.0f);
        EXPECT_GE(form->Pos.y, margin - 1.0f);
        EXPECT_LE(form->Pos.x + form->Size.x, kPhoneDisplay.x - margin + 1.0f);
        EXPECT_LE(form->Pos.y + form->Size.y, kPhoneDisplay.y - margin + 1.0f);
    }

    TEST_F(AppCommandRunnerFormTest, EscapeClosesTheFormAndRunsNothing) {
        ActivateShout();
        ASSERT_TRUE(IsFormOpen());

        ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        Settle();

        EXPECT_FALSE(IsFormOpen());
        EXPECT_TRUE(_arguments.empty());
    }

    TEST_F(AppCommandRunnerFormTest, ASwitchOfTheGameClosesTheFormAndRunsNothing) {
        ActivateShout();
        ASSERT_TRUE(IsFormOpen());

        SwitchTo("FakePlain"_intern);
        Settle();

        EXPECT_FALSE(IsFormOpen());
        EXPECT_TRUE(_arguments.empty());
        EXPECT_TRUE(_toasts.toasts.empty());
    }

    TEST_F(AppCommandRunnerFormTest, AnOpenPaletteListsNoRowOfTheGameThatWasSwitchedAway) {
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) { tools.AddCommand(CommandSaying("deal", "dealt", runs)); });
        CommandPalette palette;
        const auto gather = [this] {
            FindSources sources;
            sources.commands = _commands.GetCommands();
            return sources;
        };
        const auto frames = [&] {
            for (int i = 0; i < kSettleFrames; ++i) {
                ImGui::GetIO().DeltaTime = kFrameSeconds;
                ImGui::NewFrame();
                _commands.Sync(&Tools());
                static_cast<void>(palette.Draw(gather, _commands.GetVersion(), std::nullopt));
                ImGui::Render();
            }
        };
        const auto isListed = [this](StringView title) {
            return eastl::any_of(_index.Items().begin(), _index.Items().end(), [title](const ImGuiItemRecord& item) { return item.visible && StringView(item.label).find(title) != StringView::npos; });
        };
        palette.Open();
        frames();
        // The old game's row answers this and the new game's does not
        ImGui::GetIO().AddInputCharactersUTF8("deal");
        frames();
        ASSERT_TRUE(isListed("FakeControllable: deal"));
        const Span<const EditorCommand> before = _commands.GetCommands();

        ActivateFake([&runs](AppEditorTools& tools) { tools.AddCommand(CommandSaying("wave", "waved", runs)); });
        frames();

        ASSERT_EQ(_commands.GetCommands().data(), before.data()) << "only the version tells the two lists apart";
        ASSERT_EQ(_commands.GetCommands().size(), before.size());
        EXPECT_FALSE(isListed("FakeControllable: "));
    }

    TEST_F(AppEditorCommandsTest, ADocumentsCommandsAreRowsWhileNoAppRuns) {
        _commands.Sync(&Tools());
        const uint64_t before = _commands.GetVersion();

        AddDocument("number"_intern);
        _commands.Sync(&Tools());

        EXPECT_GT(_commands.GetVersion(), before);
        const EditorCommand* const add = FindRow("number.add");
        ASSERT_NE(add, nullptr);
        EXPECT_EQ(add->title, "Test Number: Add");
        EXPECT_EQ(add->category, EditorCommandCategory::App);
        EXPECT_FALSE(add->defaultChord.has_value());
        EXPECT_NE(FindRow("number.new"), nullptr);
        EXPECT_NE(FindRow("number.open"), nullptr);
    }

    TEST_F(AppEditorCommandsTest, AnAppsCommandThatReadsLikeADocumentsIsNeitherListedNorRun) {
        TestAppDocument* const document = AddDocument("fakecontrollable"_intern);
        int runs = 0;
        ActivateFake([&runs](AppEditorTools& tools) { tools.AddCommand(CommandSaying("add", "added", runs)); });

        _commands.Sync(&Tools());
        EditorCommandEvent::Emit("fakecontrollable.add"_intern);

        EXPECT_EQ(runs, 0);
        const EditorCommand* const row = FindRow("fakecontrollable.add");
        ASSERT_NE(row, nullptr);
        EXPECT_EQ(row->title, "Test Number: Add");
        EXPECT_EQ(_commands.GetCommands().back().id.ToStringView(), "fakecontrollable.add") << "the app's own row is not there after the document's";
        EXPECT_EQ(document->GetValue(), 0);
    }

    TEST_F(AppEditorCommandsTest, ADocumentCommandRunsOnlyWhileADocumentOfItsKindIsOpen) {
        TestAppDocument* const document = AddDocument("number"_intern);
        IntrusivePtr<AppDocumentsModel> model = New<AppDocumentsModel>();
        model->Initialize();

        EXPECT_TRUE(model->RunCommand("number.add", "4"));
        ASSERT_EQ(_toasts.toasts.size(), 1u);
        EXPECT_EQ(document->GetValue(), 0);

        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*document, "first"));
        EXPECT_TRUE(model->RunCommand("number.add", "4"));
        EXPECT_EQ(document->GetValue(), 5);

        EXPECT_TRUE(model->RunCommand("number.open", ""));
        EXPECT_TRUE(model->GetView().browseOpen);
        ASSERT_EQ(model->GetView().kinds.size(), 1u);
    }

    TEST_F(AppEditorCommandsTest, AnAgentRunsADocumentCommandWithTheArgumentItDeclares) {
        TestAppDocument* const document = AddDocument("number"_intern);
        IntrusivePtr<AppDocumentsModel> model = New<AppDocumentsModel>();
        model->Initialize();
        const DocumentCommandForwarder forwarder(*model);
        ASSERT_TRUE(AppDocuments::GetInstance().RequestOpen(*document, "first"));
        ControlService service;
        RegisterEditorCommandControl(
            service,
            [this] {
                _commands.Sync(&Tools());
                return _commands.GetCommands();
            },
            [] { return Vector<String>(); });
        const auto run = [&service](StringView params) {
            ControlReply reply;
            service.Post(MakeRequestText(1, "editor_command", params), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
            service.Drain();
            service.EndFrame();
            return reply;
        };

        const ControlReply missing = run(R"({"id":"number.add"})");
        const ControlReply added = run(R"({"id":"number.add","argument":"4"})");
        const ControlReply info = CallControlText(service, 2, "editor_commands", R"({"id":"number.add"})");
        UnregisterEditorCommandControl(service);

        EXPECT_FALSE(missing.IsOk());
        EXPECT_TRUE(added.IsOk()) << added.Text().data();
        EXPECT_EQ(document->GetValue(), 5);
        EXPECT_EQ(StringOf(MemberOf(info.Result(), "argument"), "meaning"), "what to add to the number");
    }

}  // namespace BECore::Tests
