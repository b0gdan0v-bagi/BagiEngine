#include <BECore/Application/CommandLine.h>
#include <BECore/AssetFakePanel.h>
#include <BECore/Control/ControlService.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/ScopedEditorHost.h>
#include <BECore/TestAppDocument.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <BECore/Widgets/WidgetManager.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Events/ApplicationEvents.h>
#include <Widgets/AppDocuments/AppDocuments.h>
#include <Widgets/AppDocuments/AppDocumentsModel.h>
#include <Widgets/EditorLayout/EditorCommandAccess.h>
#include <Widgets/EditorLayout/EditorCommandControl.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kExtraId = "test.extra";
        constexpr StringView kButton = "poolStrings.refresh";
        constexpr StringView kOpener = "view.poolStrings";

        /// Keeps the commands that reached a subscriber, as a panel would see them
        class CommandRecorder : public SubscriptionHolder {
        public:
            CommandRecorder() {
                Subscribe<EditorCommandEvent, &CommandRecorder::OnCommand>(this);
            }

            Vector<String> ids;
            Vector<String> arguments;
            /// Flipped by the command that opens the fake panel, as the panel's own subscriber does
            bool* openFlag = nullptr;
            StringView opens;
            /// The command asks the application to end the editor, as the subscriber of an ending row does
            bool asksToEnd = false;
            /// `mode.toggle` asks the widget manager for the other run mode, as the layout widget does
            bool togglesMode = false;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                ids.push_back(String(event.commandId.ToStringView()));
                arguments.push_back(event.argument);
                if (openFlag != nullptr && event.commandId.ToStringView() == opens) {
                    *openFlag = true;
                }
                if (togglesMode && event.commandId.ToStringView() == "mode.toggle") {
                    CoreManager::GetWidgetManager().RequestToggle();
                }
                if (asksToEnd) {
                    ApplicationEvents::EndEditorRequestEvent::Emit(true);
                }
            }
        };

        /// A panel that names one button and an open command, and is open as the test says
        class FakePanel : public IPanelControl {
        public:
            explicit FakePanel(StringView id = "FakePanel") : _id(id), _commands{String(kOpener), String(kButton)}, _openCommand(kOpener) {}

            bool open = false;

            const String& GetPanelId() const override {
                return _id;
            }
            const String& GetPanelTitle() const override {
                return _title;
            }
            PanelWindowKind GetWindowKind() const override {
                return PanelWindowKind::Floating;
            }
            bool IsPanelOpen() const override {
                return open;
            }
            const String& GetOpenCommand() const override {
                return _openCommand;
            }
            Span<const String> GetPanelCommands() const override {
                return {_commands.data(), _commands.size()};
            }
            const PanelAsset* GetPanelAsset() const override {
                return nullptr;
            }
            const PanelDataSources& GetPanelSources() const override {
                return _sources;
            }

        private:
            PanelDataSources _sources;
            String _id;
            String _title = "Fake Panel";
            Vector<String> _commands;
            String _openCommand;
        };

        /// The hidden `Dialogs` host of the Documents dialog over a registry with one document, `number`, of the name `first`
        class DocumentsHost : public SubscriptionHolder {
        public:
            DocumentsHost() {
                IntrusivePtr<TestAppDocument> added = New<TestAppDocument>("number"_intern);
                added->files[String("first")] = 1;
                added->files[String("second")] = 2;
                document = added.Get();
                EXPECT_TRUE(AppDocuments::GetInstance().Add(std::move(added)));
                _model = New<AppDocumentsModel>();
                _model->Initialize();
                Subscribe<EditorCommandEvent, &DocumentsHost::OnCommand>(this);
            }

            ~DocumentsHost() override {
                _model.Reset();
                AppDocuments::DestroyInstance();
            }

            TestAppDocument* document = nullptr;

        private:
            void OnCommand(const EditorCommandEvent& event) {
                _model->RunCommand(event.commandId.ToStringView(), StringView(event.argument));
            }

            IntrusivePtr<AppDocumentsModel> _model;
        };

        /// The table with one more row, as a game that registers a command would give it
        Vector<EditorCommand> TableWithExtraRow() {
            Vector<EditorCommand> rows;
            for (const EditorCommand& row : GetEditorCommands()) {
                rows.push_back(row);
            }
            rows.push_back({"test.extra"_intern, EditorCommandCategory::App, "Test Extra", std::nullopt, false});
            return rows;
        }

        class EditorCommandControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterEditorCommandControl(
                    service, [this] { return Span<const EditorCommand>(rows.data(), rows.size()); }, [this] { return unsaved; },
                    [this] {
                        ++readyAsked;
                        return drawn;
                    });
                for (const EditorCommand& row : GetEditorCommands()) {
                    rows.push_back(row);
                }
            }

            void TearDown() override {
                UnregisterEditorCommandControl(service);
            }

            ControlReply List(StringView params = {}) {
                return CallControlText(service, ++lastId, "editor_commands", params);
            }

            /// Posts `editor_command` and lets the frame it was deferred to end
            ControlReply Run(StringView params) {
                ControlReply reply;
                service.Post(MakeRequestText(++lastId, "editor_command", params), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
                service.Drain();
                service.EndFrame();
                return reply;
            }

            /// Whether an agent is shown the row: this host offers it and the access list allows it
            static bool IsListed(const EditorCommand& row) {
                return IsEditorCommandAvailable(row.id.ToStringView()) && !FindAgentRefusal(row.id.ToStringView());
            }

            size_t CountListed() const {
                size_t count = 0;
                for (const EditorCommand& row : rows) {
                    count += IsListed(row) ? 1 : 0;
                }
                return count;
            }

            static bool HasGroup(JsonView groups, StringView name) {
                for (const JsonView group : groups.Items()) {
                    if (StringOf(group, "group") == name) {
                        return true;
                    }
                }
                return false;
            }

            static bool HasRow(JsonView rowsArray, StringView id) {
                for (const JsonView row : rowsArray.Items()) {
                    if (StringOf(row, "id") == id) {
                        return true;
                    }
                }
                return false;
            }

            ControlService service;
            Vector<EditorCommand> rows;
            Vector<String> unsaved;
            bool drawn = true;  // the editor has drawn its first frame
            int readyAsked = 0;
            int64_t lastId = 0;
        };

    }  // namespace

    TEST_F(EditorCommandControlTest, ACommandThatArrivesBeforeTheFirstFrameRunsAfterIt) {
        CommandRecorder recorder;
        drawn = false;
        ControlReply reply;
        service.Post(MakeRequestText(++lastId, "editor_command", R"({"id":"view.poolStrings"})"), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        service.Drain();
        service.EndFrame();
        service.EndFrame();
        EXPECT_TRUE(recorder.ids.empty()) << "the panels are not set yet";

        drawn = true;
        service.EndFrame();
        ASSERT_EQ(recorder.ids.size(), 1u);
        EXPECT_EQ(recorder.ids.front(), kOpener);
        service.EndFrame();
        EXPECT_TRUE(reply.IsOk()) << reply.Text().data();
    }

    TEST_F(EditorCommandControlTest, ACallStillWaitingWhenTheRegistrationEndsIsNotEditorAndAsksNoMore) {
        CommandRecorder recorder;
        drawn = false;
        ControlReply reply;
        service.Post(MakeRequestText(++lastId, "editor_command", R"({"id":"view.poolStrings"})"), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        service.Drain();
        service.EndFrame();
        const int asked = readyAsked;

        UnregisterEditorCommandControl(service);
        service.EndFrame();
        EXPECT_EQ(reply.ErrorCode(), String(EditorControlErrors::kNotEditor)) << reply.Text().data();
        EXPECT_EQ(readyAsked, asked);
        EXPECT_TRUE(recorder.ids.empty());
    }

    TEST_F(EditorCommandControlTest, GroupsCountTheRowsAnAgentMayRun) {
        const ControlReply reply = List();
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        const JsonView groups = MemberOf(reply.Result(), "groups");
        EXPECT_EQ(IntOf(reply.Result(), "total"), static_cast<int64_t>(CountListed()));
        int64_t sum = 0;
        for (const JsonView group : groups.Items()) {
            sum += IntOf(group, "count").value_or(0);
        }
        EXPECT_EQ(sum, static_cast<int64_t>(CountListed()));
        EXPECT_TRUE(HasGroup(groups, "view"));
        EXPECT_TRUE(HasGroup(groups, "play"));
        for (const StringView denied : {"terminal"}) {
            EXPECT_FALSE(HasGroup(groups, denied)) << String(denied).c_str();
        }
    }

    TEST_F(EditorCommandControlTest, ARowAddedToTheTableShowsInEveryTierWithNoOtherChange) {
        const int64_t before = IntOf(List().Result(), "total").value_or(-1);
        rows = TableWithExtraRow();

        const ControlReply groups = List();
        EXPECT_EQ(IntOf(groups.Result(), "total"), before + 1);
        EXPECT_TRUE(HasGroup(MemberOf(groups.Result(), "groups"), "test"));
        EXPECT_TRUE(HasRow(MemberOf(List(R"({"group":"test"})").Result(), "rows"), kExtraId));
        EXPECT_TRUE(HasRow(MemberOf(List(R"({"query":"test extra"})").Result(), "rows"), kExtraId));

        const ControlReply info = List(R"({"id":"test.extra"})");
        ASSERT_TRUE(info.IsOk());
        EXPECT_EQ(StringOf(info.Result(), "label"), "Test Extra");
        EXPECT_EQ(StringOf(info.Result(), "group"), "test");
        EXPECT_EQ(BoolOf(info.Result(), "enabled"), true);
        EXPECT_FALSE(MemberOf(info.Result(), "denied").IsValid());
    }

    TEST_F(EditorCommandControlTest, EveryListedGroupListsItsCountOfRows) {
        const ControlReply groups = List();
        ASSERT_TRUE(groups.IsOk()) << groups.ErrorMessage().c_str();
        ASSERT_GT(MemberOf(groups.Result(), "groups").Size(), 0u);
        for (const JsonView group : MemberOf(groups.Result(), "groups").Items()) {
            const String name = StringOf(group, "group");
            const ControlReply listing = List(Format(R"({{"group":"{}"}})", name));
            ASSERT_TRUE(listing.IsOk()) << name.c_str();
            const JsonView listed = MemberOf(listing.Result(), "rows");
            EXPECT_EQ(static_cast<int64_t>(listed.Size()), std::min<int64_t>(IntOf(group, "count").value_or(0), static_cast<int64_t>(kMaxCommandRows))) << name.c_str();
            for (const JsonView row : listed.Items()) {
                EXPECT_FALSE(FindAgentRefusal(StringOf(row, "id"))) << StringOf(row, "id").c_str();
            }
        }
    }

    TEST_F(EditorCommandControlTest, AQueryUsesThePalettesSearchAndNeverListsADeniedRow) {
        const ControlReply reply = List(R"({"query":"chat"})");
        ASSERT_TRUE(reply.IsOk());
        ASSERT_TRUE(IsEditorCommandAvailable("terminal.newChat"));
        EXPECT_FALSE(HasRow(MemberOf(reply.Result(), "rows"), "terminal.newChat"));
        const ControlReply pools = List(R"({"query":"pool strings"})");
        EXPECT_TRUE(HasRow(MemberOf(pools.Result(), "rows"), kOpener));
    }

    TEST_F(EditorCommandControlTest, ANullOptionalMemberIsAnAbsentOne) {
        const ControlReply listing = List(R"({"group":null,"query":null,"id":null})");
        ASSERT_TRUE(listing.IsOk()) << listing.ErrorMessage().c_str();
        EXPECT_TRUE(HasGroup(MemberOf(listing.Result(), "groups"), "view"));

        const ControlReply ran = Run(R"({"id":"edit.undo","discard":null})");
        EXPECT_TRUE(ran.IsOk()) << ran.ErrorMessage().c_str();
        const ControlReply bare = Run(R"({"id":"edit.undo","argument":null})");
        EXPECT_TRUE(bare.IsOk()) << bare.ErrorMessage().c_str();
    }

    TEST_F(EditorCommandControlTest, ALongListingSaysTruncated) {
        for (size_t i = 0; i <= kMaxCommandRows; ++i) {
            rows.push_back({PoolString::Intern(StringView(Format("many.row{}", i))), EditorCommandCategory::App, "Many", std::nullopt, false});
        }
        const ControlReply reply = List(R"({"group":"many"})");
        ASSERT_TRUE(reply.IsOk());
        EXPECT_EQ(MemberOf(reply.Result(), "rows").Size(), kMaxCommandRows);
        EXPECT_EQ(BoolOf(reply.Result(), "truncated"), true);
        EXPECT_FALSE(MemberOf(List(R"({"group":"play"})").Result(), "truncated").IsValid());
    }

    TEST_F(EditorCommandControlTest, ARowInFullSaysItsArgumentPanelAndChord) {
        const ControlReply timeScale = List(R"({"id":"play.timeScale"})");
        ASSERT_TRUE(timeScale.IsOk());
        const JsonView argument = MemberOf(timeScale.Result(), "argument");
        EXPECT_EQ(StringOf(argument, "kind"), "Number");
        EXPECT_EQ(BoolOf(argument, "required"), true);

        const ControlReply trace = List(R"({"id":"profiler.trace"})");
        EXPECT_EQ(MemberOf(MemberOf(trace.Result(), "argument"), "values").Size(), 5u);

        const ControlReply undo = List(R"({"id":"edit.undo"})");
        EXPECT_EQ(StringOf(undo.Result(), "chord"), "Ctrl+Z");
        EXPECT_FALSE(MemberOf(undo.Result(), "argument").IsValid());
    }

    TEST_F(EditorCommandControlTest, ADeniedRowIsAnsweredWithItsReasonAndNeverEnabled) {
        for (const StringView id : {"terminal.newChat", "mcpConnect.revoke", "mcpConnect.copySetup", "todo.signIn"}) {
            const ControlReply info = List(Format(R"({{"id":"{}"}})", id));
            ASSERT_TRUE(info.IsOk()) << String(id).c_str();
            EXPECT_FALSE(StringOf(info.Result(), "denied").empty()) << String(id).c_str();
            EXPECT_EQ(BoolOf(info.Result(), "enabled"), false) << String(id).c_str();
        }
    }

    TEST_F(EditorCommandControlTest, ADeniedRowIsRefusedAndNoSubscriberHearsIt) {
        struct Attempt {
            StringView id;
            StringView argument;
        };
        const Attempt attempts[] = {{"terminal.newChat", {}}, {"mcpConnect.stop", {}}, {"mcpConnect.copySetup", {}}, {"mcpConnect.revoke", "agent-1"}, {"todo.signIn", {}}};
        CommandRecorder recorder;
        for (const Attempt& attempt : attempts) {
            const String params = attempt.argument.empty() ? Format(R"({{"id":"{}"}})", attempt.id) : Format(R"({{"id":"{}","argument":"{}"}})", attempt.id, attempt.argument);
            const ControlReply reply = Run(params);
            EXPECT_FALSE(reply.IsOk()) << params.c_str();
            EXPECT_EQ(reply.ErrorCode(), String(EditorCommandControlErrors::kCommandDenied)) << params.c_str();
            EXPECT_FALSE(reply.ErrorMessage().empty());
        }
        EXPECT_TRUE(recorder.ids.empty());
    }

    TEST_F(EditorCommandControlTest, ARowThatEndsTheEditorIsRefusedOverUnsavedEditsUnlessToldToDropThem) {
        unsaved = {"scene", "config:project"};
        CommandRecorder recorder;
        for (const StringView id : {"file.quit", "file.restart"}) {
            const ControlReply refused = Run(Format(R"({{"id":"{}"}})", id));
            EXPECT_EQ(refused.ErrorCode(), String(EditorCommandControlErrors::kUnsavedChanges)) << String(id).c_str();
            EXPECT_NE(refused.ErrorMessage().find("scene, config:project"), String::npos) << refused.ErrorMessage().c_str();
        }
        EXPECT_TRUE(recorder.ids.empty()) << "a refused row reaches no subscriber";

        EXPECT_TRUE(Run(R"({"id":"file.quit","discard":true})").IsOk());
        EXPECT_EQ(recorder.ids, (Vector<String>{"file.quit"}));
        // Any other row runs with unsaved edits, and has nothing to discard
        EXPECT_TRUE(Run(R"({"id":"edit.undo"})").IsOk());
        EXPECT_EQ(Run(R"({"id":"edit.undo","discard":true})").ErrorCode(), String(ControlErrors::kInvalidParams));
        EXPECT_EQ(Run(R"({"id":"file.quit","discard":"yes"})").ErrorCode(), String(ControlErrors::kInvalidParams));
    }

    TEST_F(EditorCommandControlTest, AnEndingRowSaysWhatEndsAndHowToReachAnEditorAgain) {
        service.SetMcpStatus({.listening = true, .port = 4321});
        CommandRecorder recorder;
        recorder.asksToEnd = true;

        const ControlReply restart = Run(R"({"id":"file.restart"})");
        ASSERT_TRUE(restart.IsOk());
        EXPECT_FALSE(StringOf(restart.Result(), "closing").empty());
        EXPECT_NE(StringOf(restart.Result(), "reconnect").find("status"), StringView::npos);

        const ControlReply quit = Run(R"({"id":"file.quit"})");
        ASSERT_TRUE(quit.IsOk());
        EXPECT_FALSE(StringOf(quit.Result(), "closing").empty());
        EXPECT_NE(StringOf(quit.Result(), "reconnect").find("--mcp --mcp-port=4321"), StringView::npos);

        recorder.asksToEnd = false;
        const ControlReply plain = Run(R"({"id":"edit.undo"})");
        EXPECT_FALSE(MemberOf(plain.Result(), "closing").IsValid());
    }

    TEST_F(EditorCommandControlTest, TheStartLineHoldsTheRelativeFoldersAsTheStartFolderResolvesThem) {
        CommandLine& commandLine = CoreManager::GetCommandLine();
        const Vector<String> previousArguments(commandLine.GetArguments().begin(), commandLine.GetArguments().end());
        const String previousFolder(commandLine.GetStartFolder().data(), commandLine.GetStartFolder().size());
        const Path folder = TestTempDirectory("start_line");
        commandLine.Set(Vector<String>{"--project=rel/project", "--content-overlay=overlay"});
        commandLine.SetStartFolder(folder.View());

        CommandRecorder recorder;
        recorder.asksToEnd = true;
        const ControlReply quit = Run(R"({"id":"file.quit"})");
        commandLine.Set(previousArguments);
        commandLine.SetStartFolder(previousFolder);

        ASSERT_TRUE(quit.IsOk()) << quit.Text().data();
        const String reconnect(StringOf(quit.Result(), "reconnect"));
        for (const auto& [flag, relative] : {Pair<StringView, StringView>{"--project", "rel/project"}, {"--content-overlay", "overlay"}}) {
            const String expected = Format("{}={}", flag, (folder / relative).LexicallyNormal().View());
            EXPECT_NE(reconnect.find(expected), String::npos) << reconnect.c_str();
        }
    }

    TEST_F(EditorCommandControlTest, AProjectRowEndsTheEditorOnlyWhenItOpensAnotherProject) {
        const ScopedProjectTemplates templates(true);
        unsaved = {"scene"};
        CommandRecorder recorder;
        for (const StringView params : {R"({"id":"project.open","argument":"/some/project"})", R"({"id":"project.new.create","argument":"here"})"}) {
            EXPECT_EQ(Run(params).ErrorCode(), String(EditorCommandControlErrors::kUnsavedChanges)) << String(params).c_str();
        }
        EXPECT_TRUE(recorder.ids.empty());
        EXPECT_TRUE(Run(R"({"id":"project.new.create","argument":"only"})").IsOk()) << "it ends nothing";
        EXPECT_EQ(Run(R"({"id":"project.new.create","argument":"only","discard":true})").ErrorCode(), String(ControlErrors::kInvalidParams));
        // An agent names what would ask the person
        for (const StringView params : {R"({"id":"project.open"})", R"({"id":"project.new.create"})", R"({"id":"project.new.chooseFolder"})", R"({"id":"project.new.create","argument":"there"})"}) {
            EXPECT_EQ(Run(params).ErrorCode(), String(ControlErrors::kInvalidParams)) << String(params).c_str();
        }

        // The model refuses a folder that does not open, and asks for nothing; the answer names the panel that says why
        FakePanel why("NewAppPanel");
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(why);
        const ControlReply refused = Run(R"({"id":"project.open","argument":"/some/project","discard":true})");
        ASSERT_TRUE(refused.IsOk()) << refused.Text().data();
        EXPECT_FALSE(MemberOf(refused.Result(), "closing").IsValid());
        EXPECT_FALSE(MemberOf(refused.Result(), "reconnect").IsValid());
        EXPECT_EQ(StringOf(MemberOf(refused.Result(), "panel"), "id"), "NewAppPanel");

        recorder.asksToEnd = true;
        const ControlReply opened = Run(R"({"id":"project.open","argument":"/some/project","discard":true})");
        ASSERT_TRUE(opened.IsOk()) << opened.Text().data();
        EXPECT_FALSE(StringOf(opened.Result(), "closing").empty());
        EXPECT_NE(StringOf(opened.Result(), "reconnect").find("status"), StringView::npos);
    }

    TEST_F(EditorCommandControlTest, ModeToggleGoesToThePlayRunModeAndBack) {
        EngineEnvironment::EnsureCoreServices();
        WidgetManager& widgets = CoreManager::GetWidgetManager();
        const RunMode before = widgets.GetMode();
        widgets.SetWidgetLoader([](RunMode) { return Vector<IntrusivePtr<IWidget>>(); });
        widgets.CreateWidgets(RunMode::Editor);
        unsaved = {"scene"};
        CommandRecorder recorder;
        recorder.togglesMode = true;

        EXPECT_EQ(Run(R"({"id":"mode.toggle"})").ErrorCode(), String(EditorCommandControlErrors::kUnsavedChanges));
        const ControlReply left = Run(R"({"id":"mode.toggle","discard":true})");
        ASSERT_TRUE(left.IsOk()) << left.Text().data();
        EXPECT_FALSE(StringOf(left.Result(), "closing").empty());
        EXPECT_NE(StringOf(left.Result(), "reconnect").find("mode.toggle"), StringView::npos);
        // What the application does at the end of the frame, and the layout widget as it dies
        UnregisterEditorCommandControl(service);
        ASSERT_TRUE(widgets.ApplyPendingMode());
        ASSERT_EQ(widgets.GetMode(), RunMode::Play);

        EXPECT_EQ(Run(R"({"id":"edit.undo"})").ErrorCode(), String(EditorControlErrors::kNotEditor));
        EXPECT_EQ(Run(R"({"id":"mode.toggle","argument":"x"})").ErrorCode(), String(ControlErrors::kInvalidParams));
        const ControlReply back = Run(R"({"id":"mode.toggle","argument":null})");
        ASSERT_TRUE(back.IsOk()) << back.Text().data();
        EXPECT_EQ(StringOf(back.Result(), "command"), "mode.toggle");
        ASSERT_TRUE(widgets.ApplyPendingMode());
        EXPECT_EQ(widgets.GetMode(), RunMode::Editor);

        widgets.CreateWidgets(before);
        widgets.SetWidgetLoader({});
    }

    TEST_F(EditorCommandControlTest, TheClientWhoseCallsTheConsoleShowsIsPassedAsTheArgument) {
        const CommandRecorder recorder;

        const ControlReply reply = Run(R"({"id":"console.showClient","argument":"terminal-1"})");

        EXPECT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(recorder.arguments, (Vector<String>{"terminal-1"}));
    }

    TEST_F(EditorCommandControlTest, ARowThatIsNoRowIsUnknown) {
        CommandRecorder recorder;
        EXPECT_EQ(Run(R"({"id":"nothing.here"})").ErrorCode(), String(EditorCommandControlErrors::kUnknownCommand));
        EXPECT_EQ(List(R"({"id":"nothing.here"})").ErrorCode(), String(EditorCommandControlErrors::kUnknownCommand));
        EXPECT_TRUE(recorder.ids.empty());
    }

    TEST_F(EditorCommandControlTest, AMalformedCallIsInvalidParams) {
        CommandRecorder recorder;
        for (const StringView params : {R"({})", R"({"id":5})", R"({"id":"play.timeScale"})", R"({"id":"play.timeScale","argument":"fast"})", R"({"id":"play.play","argument":"x"})",
                                        R"({"id":"profiler.trace","argument":"bogus"})", R"({"id":"play.play","argument":true})"}) {
            const ControlReply reply = Run(params);
            EXPECT_EQ(reply.ErrorCode(), String(ControlErrors::kInvalidParams)) << String(params).c_str();
        }
        for (const StringView params : {R"({"id":"play.play","group":"play"})", R"({"id":"play.play","query":"play"})", R"({"group":3})", R"({"query":true})"}) {
            EXPECT_EQ(List(params).ErrorCode(), String(ControlErrors::kInvalidParams)) << String(params).c_str();
        }
        EXPECT_TRUE(recorder.ids.empty());
    }

    TEST_F(EditorCommandControlTest, ARowTheHostDoesNotOfferIsUnavailable) {
        const ScopedEditorHost browser(EditorHostKind::Browser);
        CommandRecorder recorder;
        const ControlReply info = List(R"({"id":"view.generate"})");
        EXPECT_EQ(BoolOf(info.Result(), "available"), false);
        EXPECT_EQ(BoolOf(info.Result(), "enabled"), false);
        const Optional<StringView> reason = FindEditorCommandUnavailableReason("view.generate");
        ASSERT_TRUE(reason);
        EXPECT_EQ(StringOf(info.Result(), "unavailable"), String(*reason));
        const ControlReply refused = Run(R"({"id":"view.generate"})");
        EXPECT_EQ(refused.ErrorCode(), String(EditorCommandControlErrors::kCommandUnavailable));
        EXPECT_NE(refused.ErrorMessage().find(String(*reason)), String::npos) << refused.ErrorMessage().c_str();
        EXPECT_TRUE(recorder.ids.empty());

        const ControlReply offered = List(R"({"id":"scene.save"})");
        EXPECT_EQ(BoolOf(offered.Result(), "available"), true);
        EXPECT_EQ(offered.Text().find("\"unavailable\""), StringView::npos) << offered.Text().data();
    }

    TEST_F(EditorCommandControlTest, AButtonOfAClosedPanelIsRefusedWithTheCommandThatOpensIt) {
        FakePanel panel;
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(panel);
        CommandRecorder recorder;

        const ControlReply refused = Run(Format(R"({{"id":"{}"}})", kButton));
        EXPECT_EQ(refused.ErrorCode(), String(EditorCommandControlErrors::kPanelClosed));
        EXPECT_NE(refused.ErrorMessage().find(String(kOpener)), String::npos);
        EXPECT_TRUE(recorder.ids.empty());

        const ControlReply info = List(Format(R"({{"id":"{}"}})", kButton));
        EXPECT_EQ(BoolOf(info.Result(), "enabled"), false);
        EXPECT_EQ(StringOf(MemberOf(info.Result(), "panel"), "openCommand"), String(kOpener));
    }

    TEST_F(EditorCommandControlTest, ARunAnswersAfterTheFrameWithThePanelsState) {
        FakePanel panel;
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(panel);
        CommandRecorder recorder;
        recorder.openFlag = &panel.open;
        recorder.opens = kOpener;

        ControlReply reply;
        service.Post(MakeRequestText(1, "editor_command", Format(R"({{"id":"{}"}})", kOpener)), [&reply](const String& text) { reply = ControlReply(StringView(text.c_str(), text.size())); });
        service.Drain();
        EXPECT_TRUE(reply.Text().empty());
        service.EndFrame();
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(BoolOf(reply.Result(), "ran"), true);
        EXPECT_EQ(StringOf(reply.Result(), "command"), String(kOpener));
        const JsonView shown = MemberOf(reply.Result(), "panel");
        EXPECT_EQ(StringOf(shown, "id"), "FakePanel");
        EXPECT_EQ(BoolOf(shown, "open"), true);
    }

    TEST_F(EditorCommandControlTest, AButtonOfAnOpenPanelRuns) {
        FakePanel panel;
        panel.open = true;
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(panel);
        CommandRecorder recorder;

        const ControlReply reply = Run(Format(R"({{"id":"{}"}})", kButton));
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_EQ(BoolOf(MemberOf(reply.Result(), "panel"), "open"), true);
        ASSERT_EQ(recorder.ids.size(), 1u);
        EXPECT_EQ(recorder.ids[0], String(kButton));
    }

    TEST_F(EditorCommandControlTest, ACommandNoPanelOwnsRunsWithNoPanel) {
        CommandRecorder recorder;
        const ControlReply reply = Run(R"({"id":"viewport.frameSelected"})");
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        EXPECT_FALSE(MemberOf(reply.Result(), "panel").IsValid());
        EXPECT_FALSE(MemberOf(reply.Result(), "argument").IsValid());
        ASSERT_EQ(recorder.ids.size(), 1u);
        EXPECT_EQ(recorder.ids[0], "viewport.frameSelected");
        EXPECT_TRUE(recorder.arguments[0].empty());
    }

    TEST_F(EditorCommandControlTest, ADocumentOpenThatOpensNothingIsOpenFailedWithTheKinds) {
        DocumentsHost host;

        for (const StringView argument : {"first", "nothing/first", "number/missing"}) {
            const ControlReply reply = Run(Format(R"({{"id":"document.open","argument":"{}"}})", argument));

            EXPECT_EQ(reply.ErrorCode(), String(EditorCommandControlErrors::kOpenFailed)) << argument.data();
            EXPECT_NE(reply.ErrorMessage().find("kind/name; the kinds: number"), String::npos) << reply.ErrorMessage().c_str();
        }
        EXPECT_EQ(AppDocuments::GetInstance().GetActive(), nullptr);
    }

    TEST_F(EditorCommandControlTest, ADocumentOpenOfAGoodNameRunsAlsoWhenItWaitsOnTheQuestion) {
        DocumentsHost host;

        const ControlReply opened = Run(R"({"id":"document.open","argument":"number/first"})");
        EXPECT_EQ(BoolOf(opened.Result(), "ran"), true) << opened.Text().data();
        host.document->Set(5);
        const ControlReply waiting = Run(R"({"id":"document.open","argument":"number/second"})");

        EXPECT_EQ(BoolOf(waiting.Result(), "ran"), true) << waiting.Text().data();
        EXPECT_TRUE(AppDocuments::GetInstance().HasQuestion());

        const ControlReply unknown = Run(R"({"id":"document.open","argument":"number/missing"})");

        EXPECT_EQ(unknown.ErrorCode(), String(EditorCommandControlErrors::kOpenFailed)) << unknown.Text().data();
    }

    TEST_F(EditorCommandControlTest, TheSubscriberHearsTheArgumentAsText) {
        CommandRecorder recorder;
        ASSERT_TRUE(Run(R"({"id":"layouts.load","argument":"Mine"})").IsOk());
        ASSERT_TRUE(Run(R"({"id":"play.timeScale","argument":2})").IsOk());
        ASSERT_TRUE(Run(R"({"id":"profiler.trace","argument":"stop"})").IsOk());
        ASSERT_EQ(recorder.arguments.size(), 3u);
        EXPECT_EQ(recorder.arguments[0], "Mine");
        EXPECT_EQ(recorder.arguments[1], "2");
        EXPECT_EQ(recorder.arguments[2], "stop");
        EXPECT_EQ(StringOf(Run(R"({"id":"layouts.load","argument":"Mine"})").Result(), "argument"), "Mine");
    }

    TEST_F(EditorCommandControlTest, ARowThatIndexesTakesAWholeNumberAndNothingElse) {
        CommandRecorder recorder;
        for (const StringView id : {"activity.selectNode", "history.jump", "appPanel.perform", "appPanel.call"}) {
            for (const StringView argument : {"1.5", "-1", "\"nan\"", "\"inf\"", "\"-inf\"", "1e20", "\"1e20\"", "\"abc\"", "\"2.5\""}) {
                const ControlReply reply = Run(Format(R"({{"id":"{}","argument":{}}})", id, argument));
                EXPECT_EQ(reply.ErrorCode(), String(ControlErrors::kInvalidParams)) << String(id).c_str() << " " << String(argument).c_str();
                EXPECT_NE(reply.ErrorMessage().find(String(id)), String::npos) << "the message names the row";
            }
        }
        EXPECT_TRUE(recorder.ids.empty());
    }

    TEST_F(EditorCommandControlTest, AWholeNumberReachesTheRowAsAnIntegerWhateverItsSpelling) {
        CommandRecorder recorder;
        for (const StringView argument : {"3", "\"3\"", "3.0", "\"3.0\"", "3e0"}) {
            ASSERT_TRUE(Run(Format(R"({{"id":"history.jump","argument":{}}})", argument)).IsOk()) << String(argument).c_str();
        }
        ASSERT_TRUE(Run(R"({"id":"history.jump","argument":0})").IsOk());
        ASSERT_TRUE(Run(R"({"id":"history.jump","argument":9007199254740992})").IsOk());
        ASSERT_EQ(recorder.arguments.size(), 7u);
        for (size_t i = 0; i < 5; ++i) {
            EXPECT_EQ(recorder.arguments[i], "3") << i;
        }
        EXPECT_EQ(recorder.arguments[5], "0");
        EXPECT_EQ(recorder.arguments[6], "9007199254740992") << "no exponent form reaches an id";
    }

    TEST_F(EditorCommandControlTest, ARealNumberRowTakesAFractionAndRefusesANonFiniteOne) {
        CommandRecorder recorder;
        ASSERT_TRUE(Run(R"({"id":"play.timeScale","argument":0.5})").IsOk());
        ASSERT_EQ(recorder.arguments.size(), 1u);
        EXPECT_EQ(recorder.arguments[0], "0.5");
        for (const StringView argument : {"\"nan\"", "\"inf\"", "\"-inf\""}) {
            EXPECT_EQ(Run(Format(R"({{"id":"play.timeScale","argument":{}}})", argument)).ErrorCode(), String(ControlErrors::kInvalidParams)) << String(argument).c_str();
        }
        EXPECT_EQ(recorder.arguments.size(), 1u);
    }

    TEST_F(EditorCommandControlTest, AButtonRowNamesTheInputsOfItsPanelWithTheOneItSubmitsFirst) {
        const String asset = ReadFile(Path(__FILE__).Parent().Parent().Parent() / "config" / "panels" / "StringTablePanel.xml");
        AssetFakePanel panel("StringTablePanel", "view.stringTable", asset);
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(panel);

        const ControlReply reply = List(R"({"id":"stringTable.addKey"})");
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        const JsonView inputs = MemberOf(reply.Result(), "inputs");
        ASSERT_TRUE(inputs.IsValid());
        const JsonView first = *inputs.Items().begin();
        EXPECT_EQ(StringOf(first, "bind"), "strings.keyInput") << "it is that input's submitCommand";
        EXPECT_EQ(StringOf(first, "kind"), "text");
        bool hasCheckbox = false;
        for (const JsonView input : inputs.Items()) {
            if (StringOf(input, "bind") == "strings.highlightFit") {
                hasCheckbox = true;
                EXPECT_EQ(StringOf(input, "kind"), "bool");
                EXPECT_FALSE(StringOf(input, "help").empty()) << "the element's tooltip";
            }
        }
        EXPECT_TRUE(hasCheckbox) << "the other controls of the panel follow";
    }

    TEST_F(EditorCommandControlTest, TheInputsAreCappedAndAHelpIsClipped) {
        String asset = R"(<PanelAsset id="Many" title="Many" open="true"><sources><source name="p" model="Probe"/></sources><elements>)";
        for (int32_t i = 0; i < 12; ++i) {
            asset += Format(R"(<element type="PanelInput" id="in{}" bind="p.f{}" tooltip="{}"/>)", i, i, String(2 * kMaxInputHelpBytes, 'h'));
        }
        asset += "</elements></PanelAsset>";
        rows.push_back({"test.many"_intern, EditorCommandCategory::App, "Many", std::nullopt, false});
        AssetFakePanel panel("ManyPanel", "test.many", asset);
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(panel);

        const ControlReply reply = List(R"({"id":"test.many"})");
        ASSERT_TRUE(reply.IsOk()) << reply.Text().data();
        size_t count = 0;
        for (const JsonView input : MemberOf(reply.Result(), "inputs").Items()) {
            EXPECT_EQ(StringOf(input, "help").size(), kMaxInputHelpBytes);
            ++count;
        }
        EXPECT_EQ(count, kMaxCommandInputs);
    }

    TEST_F(EditorCommandControlTest, ARowOfARefusedPanelOrWithNoPanelListsNoInputs) {
        constexpr StringView kPlain = R"(<PanelAsset id="Chat" title="Chat" open="true"><sources><source name="p" model="Probe"/></sources><elements>
            <element type="PanelInput" id="in" bind="p.text" submitCommand="terminal.newChat"/></elements></PanelAsset>)";
        AssetFakePanel chat("NewChatPanel", "terminal.newChat", kPlain);
        const PanelControlHandle handle = PanelControlRegistry::GetInstance().Register(chat);

        const ControlReply refused = List(R"({"id":"terminal.newChat"})");
        ASSERT_TRUE(refused.IsOk()) << refused.Text().data();
        EXPECT_TRUE(MemberOf(refused.Result(), "panel").IsValid());
        EXPECT_FALSE(MemberOf(refused.Result(), "inputs").IsValid()) << "a panel the person alone may use shows no field";

        const ControlReply bare = List(R"({"id":"viewport.frameSelected"})");
        ASSERT_TRUE(bare.IsOk()) << bare.Text().data();
        EXPECT_FALSE(MemberOf(bare.Result(), "panel").IsValid());
        EXPECT_FALSE(MemberOf(bare.Result(), "inputs").IsValid());
    }

}  // namespace BECore::Tests
