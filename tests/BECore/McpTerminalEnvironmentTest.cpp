// The Terminal's MCP environment over the server the MCP panel's host holds: a `terminal-<n>` client is issued and revoked, nothing else is.

#include <BECore/Control/ControlService.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/TerminalViewText.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestShell.h>
#include <Common/Wait.h>
#include <RemoteControl/McpServer.h>
#include <Widgets/McpConnect/McpConnectHost.h>
#include <Widgets/McpConnect/McpTerminalEnvironment.h>
#include <Widgets/Terminal/TerminalChats.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kSecret = "tok-secret-0123456789abcdef";
        constexpr StringView kEmptyTable = R"({"server":"test","instructions":"","tools":[],"guide":{},"scriptGuide":"","hints":{}})";
        constexpr uint32_t kShortGraceMs = 300;

        bool Holds(McpServer& server, StringView name) {
            for (const String& held : server.GetClientNames()) {
                if (held == name) {
                    return true;
                }
            }
            return false;
        }

    }  // namespace

    class McpTerminalEnvironmentTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            // The host outlives a case and remembers what was issued through it
            McpConnectHost::DestroyInstance();
            ASSERT_NO_FATAL_FAILURE(StartServer());
        }

        void TearDown() override {
            McpConnectHost::GetInstance().SetServer(nullptr);
            _server.reset();
        }

        void StartServer() {
            auto table = McpTable::Parse(kEmptyTable);
            ASSERT_TRUE(table.has_value());
            McpServerSettings settings;
            settings.token = String(kSecret.data(), kSecret.size());
            _server = MakeUnique<McpServer>(_service, *table, std::move(settings));
            ASSERT_TRUE(_server->Start(0).has_value());
            McpConnectHost::GetInstance().SetServer(_server.get());
        }

        /// Stop MCP and Start MCP, in the order `Application` does them: the host lets the old server go while it is alive
        void Restart() {
            McpConnectHost::GetInstance().SetServer(nullptr);
            _server.reset();
            StartServer();
        }

        /// The chats with the real environment and revoke, over a program that waits for a line
        static void Prepare(TerminalChats& chats, const TestTempFolder& folder) {
            chats.SetWorkingDirectory(folder.PathOf("."));
            chats.SetKillGraceMs(kShortGraceMs);
            chats.SetProgram(TestShellArguments("echo ready; read x"));
        }

        static String BeginChat(TerminalChats& chats, TerminalChatId& id) {
            const std::expected<TerminalChatId, String> added = chats.Add(TerminalLauncherKind::Shell);
            EXPECT_TRUE(added);
            id = added ? *added : 0;
            EXPECT_EQ(chats.Begin(id), TerminalBeginResult::Started);
            const TerminalChatView* const view = chats.Find(id);
            return view != nullptr ? view->clientName : String();
        }

        ControlService _service;
        UniquePtr<McpServer> _server;
    };

    TEST_F(McpTerminalEnvironmentTest, AChatBegunAgainAfterARestartKeepsItsNewClientUnderANewName) {
        if (TestShell().empty()) {
            GTEST_SKIP() << "no POSIX shell for the scripts";
        }
        const TestTempFolder folder("mcp_terminal_restart");
        TerminalChats chats;
        Prepare(chats, folder);
        TerminalChatId id = 0;
        const String first = BeginChat(chats, id);

        ASSERT_NO_FATAL_FAILURE(Restart());
        ASSERT_EQ(chats.Begin(id), TerminalBeginResult::Started);

        const String second = chats.Find(id)->clientName;
        EXPECT_NE(second, first) << "the history tells authors apart by name";
        EXPECT_TRUE(Holds(*_server, second));
    }

    TEST_F(McpTerminalEnvironmentTest, AChatOfTheOldServerThatClosesOrEndsLeavesTheNewClientsAlone) {
        if (TestShell().empty()) {
            GTEST_SKIP() << "no POSIX shell for the scripts";
        }
        const TestTempFolder folder("mcp_terminal_restart");
        TerminalChats chats;
        Prepare(chats, folder);
        TerminalChatId closed = 0;
        TerminalChatId ended = 0;
        TerminalChatId newer = 0;
        TerminalChatId newest = 0;
        BeginChat(chats, closed);
        BeginChat(chats, ended);
        ASSERT_NO_FATAL_FAILURE(Restart());
        const String newerName = BeginChat(chats, newer);
        const String newestName = BeginChat(chats, newest);

        ASSERT_TRUE(chats.Close(closed));
        ASSERT_TRUE(WaitUntil([&] {
            chats.Update();
            return RunsText(chats.GetSession(ended)->GetView()).find("ready") != String::npos;
        }));
        chats.GetSession(ended)->SendKey(TerminalKey::Enter);
        ASSERT_TRUE(WaitUntil([&] {
            chats.Update();
            return chats.Find(ended)->phase == TerminalSessionPhase::Exited;
        }));

        EXPECT_TRUE(Holds(*_server, newerName));
        EXPECT_TRUE(Holds(*_server, newestName));
    }

    TEST_F(McpTerminalEnvironmentTest, AnIssuedEnvironmentHoldsTheAddressAndATerminalClientsToken) {
        const Optional<McpTerminalEnvironment> environment = IssueMcpTerminalEnvironment();

        ASSERT_TRUE(environment);
        EXPECT_EQ(environment->url, Format("http://127.0.0.1:{}/mcp", _server->GetPort()));
        EXPECT_EQ(environment->clientName, "terminal-1");
        EXPECT_FALSE(environment->token.empty());
        EXPECT_NE(environment->token, StringView(kSecret)) << "the lasting token is not handed out";
        EXPECT_EQ(environment->clientName.find(environment->token.c_str()), String::npos) << "the name is not the secret";
        EXPECT_TRUE(Holds(*_server, environment->clientName));
        EXPECT_TRUE(_server->ExportHandover().clients.empty()) << "a chat ends with its editor, so no handover holds it";
    }

    TEST_F(McpTerminalEnvironmentTest, RevokingTheNameEndsTheClientOnce) {
        const Optional<McpTerminalEnvironment> environment = IssueMcpTerminalEnvironment();
        ASSERT_TRUE(environment);

        EXPECT_TRUE(RevokeMcpTerminalClient(environment->clientName, environment->generation));
        EXPECT_FALSE(Holds(*_server, environment->clientName));
        EXPECT_FALSE(RevokeMcpTerminalClient(environment->clientName, environment->generation)) << "a second revoke has nothing to end";
    }

    TEST_F(McpTerminalEnvironmentTest, ARevokeOfAnotherGenerationIsRefused) {
        const Optional<McpTerminalEnvironment> environment = IssueMcpTerminalEnvironment();
        ASSERT_TRUE(environment);

        McpConnectHost::GetInstance().SetServer(_server.get());

        EXPECT_FALSE(RevokeMcpTerminalClient(environment->clientName, environment->generation));
        EXPECT_TRUE(Holds(*_server, environment->clientName));
        EXPECT_TRUE(RevokeMcpTerminalClient(environment->clientName, McpConnectHost::GetInstance().GetGeneration()));
    }

    TEST_F(McpTerminalEnvironmentTest, ANameThatIsNotATerminalClientIsRefused) {
        const McpServer::IssuedClient agent = _server->IssueClient("agent");
        ASSERT_EQ(agent.name, "agent-1");

        EXPECT_FALSE(RevokeMcpTerminalClient("agent-1", McpConnectHost::GetInstance().GetGeneration()));
        EXPECT_FALSE(RevokeMcpTerminalClient("terminals-1", McpConnectHost::GetInstance().GetGeneration()));
        EXPECT_FALSE(RevokeMcpTerminalClient("terminal", McpConnectHost::GetInstance().GetGeneration()));
        EXPECT_FALSE(RevokeMcpTerminalClient("", McpConnectHost::GetInstance().GetGeneration()));
        EXPECT_TRUE(Holds(*_server, "agent-1"));
    }

    TEST_F(McpTerminalEnvironmentTest, TheGenerationMovesWhenTheHostsServerIsSetAgainAndTheIssuedEnvironmentCarriesIt) {
        const McpServerState before = GetMcpServerState();
        const Optional<McpTerminalEnvironment> first = IssueMcpTerminalEnvironment();
        ASSERT_TRUE(first);
        EXPECT_TRUE(before.listening);
        EXPECT_EQ(first->generation, before.generation);

        McpConnectHost::GetInstance().SetServer(nullptr);
        EXPECT_FALSE(GetMcpServerState().listening);
        EXPECT_NE(GetMcpServerState().generation, before.generation);
        McpConnectHost::GetInstance().SetServer(_server.get());

        const McpServerState after = GetMcpServerState();
        EXPECT_TRUE(after.listening);
        EXPECT_NE(after.generation, before.generation) << "a server set again is a new generation, even the same object";
        const Optional<McpTerminalEnvironment> second = IssueMcpTerminalEnvironment();
        ASSERT_TRUE(second);
        EXPECT_EQ(second->generation, after.generation);
        EXPECT_NE(second->generation, first->generation);
    }

    TEST_F(McpTerminalEnvironmentTest, AServerThatDoesNotListenIsNotListeningInTheState) {
        _server->Stop();

        EXPECT_FALSE(GetMcpServerState().listening);
    }

    TEST_F(McpTerminalEnvironmentTest, NoServerGivesNoEnvironmentAndRevokesNothing) {
        McpConnectHost::GetInstance().SetServer(nullptr);

        EXPECT_FALSE(IssueMcpTerminalEnvironment());
        EXPECT_FALSE(RevokeMcpTerminalClient("terminal-1", McpConnectHost::GetInstance().GetGeneration()));
    }

    TEST_F(McpTerminalEnvironmentTest, AServerThatDoesNotListenGivesNoEnvironment) {
        _server->Stop();

        EXPECT_FALSE(IssueMcpTerminalEnvironment());
    }

}  // namespace BECore::Tests
