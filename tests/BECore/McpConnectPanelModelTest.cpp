// The MCP panel's model over fake server answers: the view, the clients table, the commands and the rule that a token reaches the clipboard only.

#include <BECore/Control/ControlService.h>
#include <BECore/EditorLayoutHostProbe.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/ScopedEditorHost.h>
#include <Common/AllocCheck.h>
#include <Common/EditorCommandRecorder.h>
#include <Common/EngineEnvironment.h>
#include <Common/FakeEditorPanel.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/TestText.h>
#include <Common/ToastRecorder.h>
#include <Events/ApplicationEvents.h>
#include <RemoteControl/McpServer.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorHost.h>
#include <Widgets/EditorLayout/EditorPanelIds.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/IEditorLayoutHost.h>
#include <Widgets/McpConnect/EditorAgents.h>
#include <Widgets/McpConnect/McpConnectHost.h>
#include <Widgets/McpConnect/McpConnectPanelModel.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr int kSteadyFrames = 10;
        constexpr uint16_t kPort = 8321;
        constexpr StringView kSecret = "tok-secret-0123456789abcdef";
        constexpr StringView kEmptyTable = R"({"server":"test","instructions":"","tools":[],"guide":{},"scriptGuide":"","hints":{}})";

        /// The rows of the combo over the shipped list
        constexpr int32_t kOpenCodeRow = 1;
        constexpr int32_t kGeminiRow = 2;
        /// The person's first entry with a setup stands after the shipped ones
        constexpr int32_t kMineRow = 4;
        constexpr int32_t kOtherRow = 4;

        String SetupOf(StringView key) {
            return MakeMcpConnectSetup(EditorAgentCatalog::GetInstance().Find(key), kPort, kSecret);
        }

        /// What the model sends: toasts, the MCP server requests and the Console command
        class Recorder : public SubscriptionHolder {
        public:
            Recorder() {
                Subscribe<ApplicationEvents::StartMcpServerRequestEvent, &Recorder::OnStart>(this);
                Subscribe<ApplicationEvents::StopMcpServerRequestEvent, &Recorder::OnStop>(this);
            }

            void OnStart(const ApplicationEvents::StartMcpServerRequestEvent&) {
                ++starts;
            }

            void OnStop(const ApplicationEvents::StopMcpServerRequestEvent&) {
                ++stops;
            }

            ToastRecorder toasts;
            EditorCommandRecorder commands;
            int starts = 0;
            int stops = 0;
        };

    }  // namespace

    /// The model over answers the test sets (no server, no clipboard) and a fake host with a folder of its own for the preference
    class McpConnectPanelModelTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            _directory = TestTempDirectory("McpConnectPanelModel");
            MakeEmptyDirectory(_directory);
            _host.emplace(_directory);
            EditorAgentCatalog::DestroyInstance();
            _handle = EditorLayoutHostRegistry::GetInstance().Register(*_host);
            McpConnectPanelServices services;
            services.status = [this] { return status; };
            services.clientNames = [this] { return names; };
            services.clientStats = [this] { return stats; };
            services.issue = [this](StringView prefix) -> Optional<McpConnectIssued> {
                if (!status.listening) {
                    return std::nullopt;
                }
                ++issued;
                lastPrefix = String(prefix);
                return McpConnectIssued{Format("{}-{}", prefix, issued), String(kSecret), status.port};
            };
            services.revoke = [this](StringView name) {
                revoked.push_back(String(name));
                return name != "unknown-1";
            };
            services.copyText = [this](StringView text) {
                copied.push_back(String(text));
                return copyWorks;
            };
            services.clock = [this] { return now; };
            services.agentsFile = [this] { return AgentsFile(); };
            _model = New<McpConnectPanelModel>();
            _model->SetServices(std::move(services));
            _model->Initialize();
        }

        void TearDown() override {
            _model.Reset();
            EditorAgentCatalog::DestroyInstance();
            _handle.Reset();
            _host.reset();
            RemoveDirectory(_directory);
        }

        Path AgentsFile() const {
            return _directory / kEditorAgentsFileName;
        }

        /// The person's list, read as the panel reads it when it opens
        void WriteAgents(StringView entries) {
            WriteFile(AgentsFile(), Format("<root>{}</root>", entries));
            _model->OnOpenChanged(true);
            _model->Update();
        }

        void Listen() {
            status = {true, kPort};
            _model->Update();
        }

        const McpConnectPanelView& View() const {
            return _model->GetView();
        }

        /// What the asset's controls write
        McpConnectPanelView& Edit() {
            return _model->GetView();
        }

        bool Run(const PoolString& id, StringView argument = {}) {
            return _model->RunCommand(id.ToStringView(), argument);
        }

        McpConnectClientStat Stat(StringView name, uint32_t calls, uint32_t errors, StringView tool, StringView error, int64_t age) {
            McpConnectClientStat stat;
            stat.name = String(name);
            stat.calls = calls;
            stat.errors = errors;
            stat.lastTool = String(tool);
            stat.lastError = String(error);
            stat.ageSeconds = age;
            return stat;
        }

        Path _directory;
        Optional<ProbeEditorLayoutHost> _host;
        EditorLayoutHostHandle _handle;
        IntrusivePtr<McpConnectPanelModel> _model;
        Recorder recorder;
        McpConnectStatus status;
        Vector<String> names;
        Vector<McpConnectClientStat> stats;
        Vector<String> revoked;
        Vector<String> copied;
        String lastPrefix;
        bool copyWorks = true;
        int issued = 0;
        double now = 100.0;
    };

    TEST_F(McpConnectPanelModelTest, OffShowsNoAddressNoRowsAndOnlyStart) {
        _model->Update();
        EXPECT_TRUE(View().supported);
        EXPECT_FALSE(View().listening);
        EXPECT_EQ(View().statusText, "MCP: off");
        EXPECT_TRUE(View().addressText.empty());
        EXPECT_TRUE(View().canStart);
        EXPECT_FALSE(View().canStop);
        EXPECT_FALSE(View().canCopySetup);
        EXPECT_TRUE(View().rows.empty());
    }

    TEST_F(McpConnectPanelModelTest, ListeningShowsTheAddressAndTheLastingClientFirst) {
        names = {"agent-1"};
        Listen();
        EXPECT_EQ(View().statusText, "MCP: listening");
        EXPECT_EQ(View().addressText, "http://127.0.0.1:8321/mcp");
        EXPECT_FALSE(View().canStart);
        EXPECT_TRUE(View().canStop);
        EXPECT_TRUE(View().canCopySetup);
        ASSERT_EQ(View().rows.size(), 2u);
        EXPECT_EQ(At(View().rows, 0).name, "mcp");
        EXPECT_FALSE(At(View().rows, 0).canRevoke);
        EXPECT_EQ(At(View().rows, 1).name, "agent-1");
        EXPECT_TRUE(At(View().rows, 1).canRevoke);
    }

    TEST_F(McpConnectPanelModelTest, ARowJoinsTheClientsCallsAndErrors) {
        names = {"agent-1", "terminal-2"};
        stats = {Stat("agent-1", 5, 2, "scene_set", "no such node", 12), Stat("agentchat", 9, 0, "scene_get", "", 1)};
        Listen();

        ASSERT_EQ(View().rows.size(), 3u);
        const McpConnectClientRow& agent = At(View().rows, 1);
        EXPECT_EQ(agent.lastCallText, "12 s ago");
        EXPECT_EQ(agent.toolText, "scene_set");
        EXPECT_EQ(agent.calls, 5u);
        EXPECT_EQ(agent.errors, 2u);
        EXPECT_EQ(agent.errorText, "no such node");
        EXPECT_TRUE(agent.hasError);
        EXPECT_EQ(agent.errorStyle, PanelTextStyle::Error);

        const McpConnectClientRow& quiet = At(View().rows, 2);
        EXPECT_EQ(quiet.name, "terminal-2");
        EXPECT_EQ(quiet.lastCallText, "never");
        EXPECT_EQ(quiet.errors, 0u);
        EXPECT_FALSE(quiet.hasError);
        EXPECT_EQ(quiet.errorStyle, PanelTextStyle::Disabled);
    }

    TEST_F(McpConnectPanelModelTest, TheTurnsClientIsNotListed) {
        stats = {Stat("agentchat", 9, 0, "scene_get", "", 1)};
        Listen();
        ASSERT_EQ(View().rows.size(), 1u);
        EXPECT_EQ(At(View().rows, 0).name, "mcp");
        EXPECT_EQ(At(View().rows, 0).calls, 0u);
    }

    TEST_F(McpConnectPanelModelTest, RowsAreAskedForOnceASecondAndAfterACommand) {
        Listen();
        names = {"agent-1"};
        now += 0.5;
        _model->Update();
        EXPECT_EQ(View().rows.size(), 1u);

        now += 0.6;
        _model->Update();
        EXPECT_EQ(View().rows.size(), 2u);
    }

    TEST_F(McpConnectPanelModelTest, AClientThatLeavesIsDroppedAndItsCellsFollow) {
        names = {"agent-1"};
        stats = {Stat("agent-1", 1, 0, "poke", "", 3)};
        Listen();
        names.clear();
        stats.clear();
        now += 2.0;
        _model->Update();
        ASSERT_EQ(View().rows.size(), 1u);
        EXPECT_EQ(At(View().rows, 0).name, "mcp");
    }

    TEST_F(McpConnectPanelModelTest, ASteadyFrameAllocatesNothing) {
        names = {"agent-1", "terminal-2"};
        stats = {Stat("agent-1", 5, 2, "scene_set", "no such node", 12)};
        Listen();
        _model->Update();

        ExpectNoAllocations([&] {
            for (int i = 0; i < kSteadyFrames; ++i) {
                _model->Update();
            }
        });
    }

    TEST_F(McpConnectPanelModelTest, RevokingAnIssuedClientEndsItAndRefreshesTheRows) {
        names = {"agent-1"};
        Listen();
        names.clear();

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectRevoke, "agent-1"));
        _model->Update();

        ASSERT_EQ(revoked.size(), 1u);
        EXPECT_EQ(revoked[0], "agent-1");
        EXPECT_EQ(View().rows.size(), 1u);
    }

    TEST_F(McpConnectPanelModelTest, RevokeRefusesTheLastingClientAndANameTheServerDoesNotKnow) {
        Listen();

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectRevoke, "mcp"));
        EXPECT_TRUE(revoked.empty());
        ASSERT_EQ(recorder.toasts.recorded.size(), 1u);

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectRevoke, "unknown-1"));
        EXPECT_EQ(recorder.toasts.recorded[0].level, ToastLevel::Warning);
        ASSERT_EQ(recorder.toasts.recorded.size(), 2u);
        EXPECT_EQ(recorder.toasts.recorded[1].level, ToastLevel::Warning);
        EXPECT_TRUE(Contains(recorder.toasts.recorded[1].text, "unknown-1"));
    }

    TEST_F(McpConnectPanelModelTest, CopySetupIssuesOneClientPerPressAndCopiesTheChosenAgentsText) {
        Listen();
        Edit().agent = kOpenCodeRow;
        _model->Update();

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectCopySetup));

        EXPECT_EQ(issued, 1);
        EXPECT_EQ(lastPrefix, "agent");
        ASSERT_EQ(copied.size(), 1u);
        EXPECT_EQ(copied[0], SetupOf("opencode"));

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectCopySetup));
        EXPECT_EQ(issued, 2);
        EXPECT_EQ(copied.size(), 2u);
    }

    TEST_F(McpConnectPanelModelTest, TheTokenIsOnTheClipboardAndInNoViewOrToast) {
        Listen();
        for (int32_t row = 0; row <= kOtherRow; ++row) {
            Edit().agent = row;
            _model->Update();
            EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectCopySetup));
            EXPECT_TRUE(Contains(copied.back(), kSecret)) << row;
            EXPECT_FALSE(Contains(View().setupPreview, kSecret));
            EXPECT_TRUE(Contains(View().setupPreview, kMcpConnectTokenPlaceholder));
        }
        _model->Update();
        for (const auto& [level, text] : recorder.toasts.recorded) {
            EXPECT_EQ(level, ToastLevel::Info) << text;
            EXPECT_FALSE(Contains(text, kSecret)) << text;
        }
        EXPECT_TRUE(Contains(recorder.toasts.recorded.front().text, "agent-1"));
        EXPECT_FALSE(Contains(View().error, kSecret));
        for (const McpConnectClientRow& row : View().rows) {
            EXPECT_FALSE(Contains(row.name, kSecret));
            EXPECT_FALSE(Contains(row.errorText, kSecret));
        }
    }

    TEST_F(McpConnectPanelModelTest, CopySetupWithNoServerIsAWarningAndIssuesNothing) {
        _model->Update();

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectCopySetup));

        EXPECT_EQ(issued, 0);
        EXPECT_TRUE(copied.empty());
        ASSERT_EQ(recorder.toasts.recorded.size(), 1u);
        EXPECT_EQ(recorder.toasts.recorded[0].level, ToastLevel::Warning);
    }

    TEST_F(McpConnectPanelModelTest, ACopyThatFailsRevokesTheClientItIssued) {
        Listen();
        copyWorks = false;

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectCopySetup));

        ASSERT_EQ(revoked.size(), 1u);
        EXPECT_EQ(revoked[0], "agent-1");
        for (const RecordedToast& toast : recorder.toasts.recorded) {
            EXPECT_FALSE(Contains(toast.text, kSecret));
        }
        // The revocation is told first, then why
        ASSERT_EQ(recorder.toasts.recorded.size(), 2u);
        EXPECT_EQ(recorder.toasts.recorded[0].level, ToastLevel::Info);
        EXPECT_EQ(recorder.toasts.recorded[1].level, ToastLevel::Warning);
    }

    TEST_F(McpConnectPanelModelTest, StartAndStopSendTheServerRequests) {
        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectStart));
        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectStop));
        EXPECT_EQ(recorder.starts, 1);
        EXPECT_EQ(recorder.stops, 1);
    }

    TEST_F(McpConnectPanelModelTest, ShowCallsOpensTheConsoleOnTheClient) {
        FakeEditorPanel console;
        EditorPanelHandle handle = EditorPanelRegistry::GetInstance().Register(EditorPanelIds::kConsole, console);

        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectShowCalls, "terminal-3"));

        EXPECT_TRUE(console.isOpen);
        ASSERT_FALSE(recorder.commands.recorded.empty());
        EXPECT_EQ(recorder.commands.recorded.back().argument, "terminal-3");
    }

    TEST_F(McpConnectPanelModelTest, EveryCommandHasThePrefixAndAnUnknownOneIsNotTaken) {
        for (const PoolString& command : McpConnectPanelModel::GetCommands()) {
            EXPECT_TRUE(command.ToStringView().starts_with("mcpConnect.")) << String(command.ToStringView());
            EXPECT_TRUE(Run(command, "mcp")) << String(command.ToStringView());
        }
        EXPECT_FALSE(_model->RunCommand("mcpConnect.other", ""));
        EXPECT_FALSE(_model->RunCommand("terminal.begin", ""));
    }

    TEST_F(McpConnectPanelModelTest, ThePreviewFollowsTheChoiceAndThePort) {
        _model->Update();
        EXPECT_TRUE(Contains(View().setupPreview, "claude mcp add"));
        EXPECT_TRUE(Contains(View().setupPreview, ":8767/mcp"));

        Edit().agent = kGeminiRow;
        Listen();
        EXPECT_TRUE(Contains(View().setupPreview, ".gemini/settings.json"));
        EXPECT_TRUE(Contains(View().setupPreview, ":8321/mcp"));
        EXPECT_EQ(View().agentItems, (Vector<String>{"Claude Code", "OpenCode", "Gemini CLI", "Codex CLI", "Other MCP client"}));
    }

    TEST_F(McpConnectPanelModelTest, AnAgentChoiceOutOfRangeIsClamped) {
        Edit().agent = 99;
        _model->Update();
        EXPECT_EQ(View().agent, kOtherRow);
    }

    TEST_F(McpConnectPanelModelTest, AnAgentOfThePersonsListIsOfferedOnlyWithASetup) {
        Listen();
        WriteAgents(R"(<agent key="mine" label="Mine" program="mine"><setup><comment>at ${url}</comment></setup></agent>)"
                    R"(<agent key="bare" label="Bare" program="bare"/>)");

        EXPECT_EQ(View().agentItems, (Vector<String>{"Claude Code", "OpenCode", "Gemini CLI", "Codex CLI", "Mine", "Other MCP client"}));
        Edit().agent = kMineRow;
        _model->Update();
        EXPECT_TRUE(Contains(View().setupPreview, "# at http://127.0.0.1:8321/mcp"));
        EXPECT_TRUE(Run(EditorCommandIds::kMcpConnectCopySetup));
        EXPECT_EQ(Back(copied), SetupOf("mine"));
    }

    TEST_F(McpConnectPanelModelTest, TheChosenAgentStaysChosenWhenTheListIsReadAgain) {
        _model->Update();
        Edit().agent = kGeminiRow;
        // Claude loses its setup, so the rows before the chosen one move
        WriteAgents(R"(<agent key="claude" label="Claude" program="claude"/>)");
        EXPECT_EQ(View().agentItems, (Vector<String>{"OpenCode", "Gemini CLI", "Codex CLI", "Other MCP client"}));
        EXPECT_EQ(View().agent, 1);
        EXPECT_TRUE(Contains(View().setupPreview, ".gemini/settings.json"));

        Edit().agent = 3;  // the other client
        WriteAgents("");
        EXPECT_EQ(View().agent, kOtherRow);

        Edit().agent = kOpenCodeRow;
        WriteAgents(R"(<agent key="opencode" label="OpenCode" program="opencode"/>)");
        EXPECT_EQ(View().agent, 1) << "a choice that is gone leaves the row, inside the list";
        EXPECT_TRUE(Contains(View().setupPreview, ".gemini/settings.json"));
    }

    TEST_F(McpConnectPanelModelTest, AutostartIsSavedWhenTheCheckboxChangesAndShownWhenAnotherWindowChangesIt) {
        _model->Update();
        EXPECT_FALSE(View().autostart);

        Edit().autostart = true;
        _model->Update();
        EXPECT_TRUE(_host->settings->GetPreferences().autostartMcp);
        EXPECT_EQ(_host->preferencesNotified, 1);
        EXPECT_TRUE(View().error.empty());
        {
            EditorSettings stored(_directory);
            stored.Load();
            EXPECT_TRUE(stored.GetPreferences().autostartMcp);
        }

        EditorPreferences changed = _host->settings->GetPreferences();
        changed.autostartMcp = false;
        _host->settings->SetPreferences(changed);
        _model->Update();
        EXPECT_FALSE(View().autostart);
        EXPECT_EQ(_host->preferencesNotified, 1);
    }

    TEST_F(McpConnectPanelModelTest, AFailedSaveOfAutostartIsShown) {
        _model->Update();
        // A folder where the file should go makes the rename fail
        MakeDirectory(_directory / "preferences.json");

        Edit().autostart = true;
        _model->Update();

        EXPECT_FALSE(View().error.empty());
        EXPECT_FALSE(View().error.empty());
    }

    TEST_F(McpConnectPanelModelTest, ABrowserPageHasNoServerToRun) {
        _model.Reset();
        const ScopedEditorHost browser(EditorHostKind::Browser);
        _model = New<McpConnectPanelModel>();
        McpConnectPanelServices services;
        services.agentsFile = [] { return Path(); };
        _model->SetServices(std::move(services));
        _model->Initialize();
        _model->Update();
        EXPECT_FALSE(View().supported);
        EXPECT_FALSE(View().canStart);
    }

    /// The same model over the real server of `McpConnectHost`: the default answers, not the fakes
    TEST(McpConnectPanelModelServerTest, ReadsTheRunningServerThroughTheHost) {
        EngineEnvironment::EnsureCoreServices();
        auto table = McpTable::Parse(kEmptyTable);
        ASSERT_TRUE(table.has_value());
        ControlService service;
        McpServerSettings settings;
        settings.token = String(kSecret.data(), kSecret.size());
        McpServer server(service, *table, std::move(settings));
        const auto port = server.Start(0);
        ASSERT_TRUE(port.has_value());
        McpConnectHost::GetInstance().SetServer(&server);
        {
            Recorder recorder;
            IntrusivePtr<McpConnectPanelModel> model = New<McpConnectPanelModel>();
            McpConnectPanelServices services;
            services.copyText = [](StringView) { return true; };  // the clipboard of a test run is not ours
            services.agentsFile = [] { return Path(); };
            model->SetServices(std::move(services));
            model->Initialize();
            model->Update();
            EXPECT_TRUE(model->GetView().listening);
            EXPECT_TRUE(Contains(model->GetView().addressText, Format(":{}/mcp", *port)));

            const auto held = server.IssueClient("terminal");
            EXPECT_TRUE(model->RunCommand(EditorCommandIds::kMcpConnectCopySetup.View(), ""));
            model->OnOpenChanged(true);
            model->Update();
            // The lasting client, the terminal's and the one Copy setup made
            EXPECT_EQ(model->GetView().rows.size(), 3u);

            EXPECT_TRUE(model->RunCommand(EditorCommandIds::kMcpConnectRevoke.View(), held.name));
            model->Update();
            EXPECT_EQ(model->GetView().rows.size(), 2u);
        }
        McpConnectHost::GetInstance().SetServer(nullptr);
    }

}  // namespace BECore::Tests
