#include <BECore/Control/ControlService.h>
#include <Common/ControlTestSupport.h>
#include <Common/Require.h>
#include <Widgets/AgentChat/AgentChatSession.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kReadyPoll = R"({"backend":"fake","state":"ready"})";

        /// The item @p index of the array @p array; an invalid view when there is none
        JsonView ItemOf(JsonView array, size_t index) {
            size_t at = 0;
            for (const JsonView item : array.Items()) {
                if (at++ == index) {
                    return item;
                }
            }
            return JsonView();
        }

        /// The service plays the sidecar: every report of the turn @p turn is a call through a `ControlService` of its own
        class AgentChatSessionTest : public ::testing::Test {
        protected:
            AgentChatSessionTest() : session([this] { return now; }) {}

            void SetUp() override {
                session.RegisterControl(service);
            }

            ControlReply Call(StringView method, StringView params = "{}") {
                return CallControlText(service, ++_nextId, method, params);
            }

            ControlReply Call(StringView method, const char* params) {
                return Call(method, StringView(params));
            }

            ControlReply Call(StringView method, const String& params) {
                return Call(method, StringView(params.c_str(), params.size()));
            }

            ControlReply Report(StringView method, uint32_t turn, StringView more = {}) {
                return Call(method, more.empty() ? Format(R"({{"turn":{}}})", turn) : Format(R"({{"turn":{},{}}})", turn, more));
            }

            /// A turn the sidecar took: sent, polled and so running
            uint32_t StartTurn(StringView text = "hello") {
                Call("agentchat_poll", kReadyPoll);
                const ControlReply sent = Call("agentchat_send", Format(R"({{"text":"{}"}})", text));
                const uint32_t turn = static_cast<uint32_t>(IntOf(sent.Result(), "turn").value_or(0));
                Call("agentchat_poll", kReadyPoll);
                return turn;
            }

            static bool Stale(const ControlReply& reply) {
                return BoolOf(reply.Result(), "stale").value_or(false);
            }

            double now = 100.0;
            ControlService service;
            AgentChatSession session;

        private:
            int64_t _nextId = 0;
        };

    }  // namespace

    TEST_F(AgentChatSessionTest, APollWithNothingToDoAnswersNothing) {
        EXPECT_FALSE(session.IsServiceConnected());
        const ControlReply poll = Call("agentchat_poll", kReadyPoll);
        EXPECT_EQ(poll.Text(), StringView(R"({"id":1,"ok":true,"result":{}})"));
        EXPECT_TRUE(session.IsServiceConnected());
        EXPECT_EQ(session.GetSidecar().backend, "fake");
        EXPECT_EQ(session.GetSidecar().state, AgentChatSidecarState::Ready);
    }

    TEST_F(AgentChatSessionTest, ASendIsHandedOverByTheNextPollOnce) {
        Call("agentchat_poll", kReadyPoll);
        const ControlReply sent = Call("agentchat_send", R"({"text":"draw a coin"})");
        EXPECT_EQ(IntOf(sent.Result(), "turn"), Optional<int64_t>(1));
        EXPECT_EQ(BoolOf(sent.Result(), "serviceConnected"), Optional<bool>(true));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Queued);

        const ControlReply poll = Call("agentchat_poll", kReadyPoll);
        const JsonView request = MemberOf(poll.Result(), "request");
        ASSERT_TRUE(request.IsObject());
        EXPECT_EQ(IntOf(request, "turn"), Optional<int64_t>(1));
        EXPECT_EQ(StringOf(request, "text"), "draw a coin");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        EXPECT_FALSE(Call("agentchat_poll", kReadyPoll).Result().Find("request").has_value());
    }

    TEST_F(AgentChatSessionTest, ASendBeforeTheFirstPollWaitsForIt) {
        const ControlReply sent = Call("agentchat_send", R"({"text":"early"})");
        EXPECT_EQ(BoolOf(sent.Result(), "serviceConnected"), Optional<bool>(false));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Queued);

        const ControlReply poll = Call("agentchat_poll", kReadyPoll);
        EXPECT_EQ(StringOf(MemberOf(poll.Result(), "request"), "text"), "early");
    }

    TEST_F(AgentChatSessionTest, ADeltaAToolAndTheEndFillTheTranscript) {
        const uint32_t turn = StartTurn("hi");
        EXPECT_FALSE(Stale(Report("agentchat_delta", turn, R"("text":"Hel")")));
        EXPECT_FALSE(Stale(Report("agentchat_tool", turn, R"("call":"c1","name":"scene_get","state":"running")")));
        EXPECT_FALSE(Stale(Report("agentchat_delta", turn, R"("text":"lo")")));
        EXPECT_FALSE(Stale(Report("agentchat_tool", turn, R"("call":"c1","name":"scene_get","state":"done","summary":"3 nodes")")));
        EXPECT_FALSE(Stale(Report("agentchat_done", turn, R"("status":"ok")")));

        const ControlReply state = Call("agentchat_state");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "turn"), "state"), "Done");
        const JsonView messages = MemberOf(state.Result(), "messages");
        ASSERT_EQ(messages.Size(), 2u);
        const JsonView reply = ItemOf(messages, 1);
        EXPECT_EQ(StringOf(reply, "role"), "assistant");
        EXPECT_EQ(StringOf(reply, "text"), "Hello");
        const JsonView tools = MemberOf(reply, "tools");
        ASSERT_EQ(tools.Size(), 1u);
        const JsonView tool = ItemOf(tools, 0);
        EXPECT_EQ(StringOf(tool, "state"), "done");
        EXPECT_EQ(StringOf(tool, "summary"), "3 nodes");
        EXPECT_FALSE(session.IsTurnInWork());
    }

    TEST_F(AgentChatSessionTest, AReportOfAnotherTurnIsStaleAndChangesNothing) {
        const uint32_t turn = StartTurn();
        const uint64_t version = session.GetVersion();
        EXPECT_TRUE(Stale(Report("agentchat_delta", turn + 1, R"("text":"x")")));
        EXPECT_TRUE(Stale(Report("agentchat_tool", turn + 1, R"("call":"c","name":"t","state":"done")")));
        EXPECT_TRUE(Stale(Report("agentchat_done", turn + 1, R"("status":"ok")")));
        EXPECT_EQ(session.GetVersion(), version);
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        Report("agentchat_done", turn, R"("status":"ok")");
        EXPECT_TRUE(Stale(Report("agentchat_delta", turn, R"("text":"late")")));
        EXPECT_EQ(session.GetMessages().size(), 1u);
    }

    TEST_F(AgentChatSessionTest, ASecondSendWhileATurnIsInWorkIsBusy) {
        StartTurn();
        const ControlReply second = Call("agentchat_send", R"({"text":"again"})");
        EXPECT_EQ(second.ErrorCode(), "agentchat_busy");
        EXPECT_EQ(session.GetMessages().size(), 1u);
    }

    TEST_F(AgentChatSessionTest, BadParamsAreInvalid) {
        EXPECT_EQ(Call("agentchat_send", R"({"text":""})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("agentchat_send", R"({})").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("agentchat_send", R"({"text":7})").ErrorCode(), "invalid_params");
        const String tooLong = Format(R"({{"text":"{}"}})", String(AgentChatSession::kMaxMessageBytes + 1, 'a'));
        EXPECT_EQ(Call("agentchat_send", tooLong).ErrorCode(), "invalid_params");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Idle);

        EXPECT_EQ(Call("agentchat_poll", R"({"state":"sleeping"})").ErrorCode(), "invalid_params");
        const uint32_t turn = StartTurn();
        EXPECT_EQ(Report("agentchat_done", turn, R"("status":"finished")").ErrorCode(), "invalid_params");
        EXPECT_EQ(Report("agentchat_tool", turn, R"("call":"c","name":"t","state":"paused")").ErrorCode(), "invalid_params");
        EXPECT_EQ(Report("agentchat_tool", turn, R"("name":"t","state":"done")").ErrorCode(), "invalid_params");
        EXPECT_EQ(Call("agentchat_delta", R"({"text":"x"})").ErrorCode(), "invalid_params");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);
    }

    TEST_F(AgentChatSessionTest, AStopAsksForACancelUntilTheSidecarEndsTheTurn) {
        const uint32_t turn = StartTurn();
        EXPECT_TRUE(Call("agentchat_stop").IsOk());
        for (int poll = 0; poll < 2; ++poll) {
            EXPECT_EQ(IntOf(Call("agentchat_poll", kReadyPoll).Result(), "cancel"), Optional<int64_t>(turn));
        }
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        Report("agentchat_done", turn, R"("status":"cancelled")");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Cancelled);
        EXPECT_FALSE(Call("agentchat_poll", kReadyPoll).Result().Find("cancel").has_value());
        EXPECT_EQ(Call("agentchat_stop").ErrorCode(), "agentchat_no_turn");
    }

    TEST_F(AgentChatSessionTest, AStopOfAQueuedTurnNeedsNoSidecar) {
        Call("agentchat_send", R"({"text":"x"})");
        EXPECT_TRUE(Call("agentchat_stop").IsOk());
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Cancelled);
        EXPECT_FALSE(Call("agentchat_poll", kReadyPoll).Result().Find("request").has_value());
    }

    TEST_F(AgentChatSessionTest, AClearTellsTheSidecarToResetOnceAndIsRefusedWhileATurnIsInWork) {
        const uint32_t turn = StartTurn();
        EXPECT_EQ(Call("agentchat_clear").ErrorCode(), "agentchat_busy");
        EXPECT_EQ(session.GetMessages().size(), 1u);

        Report("agentchat_done", turn, R"("status":"ok")");
        EXPECT_TRUE(Call("agentchat_clear").IsOk());
        EXPECT_TRUE(session.GetMessages().empty());
        EXPECT_EQ(BoolOf(Call("agentchat_poll", kReadyPoll).Result(), "reset"), Optional<bool>(true));
        EXPECT_FALSE(Call("agentchat_poll", kReadyPoll).Result().Find("reset").has_value());

        // Turn ids go on counting after a Clear, so a late report of the old turn stays stale
        const ControlReply next = Call("agentchat_send", R"({"text":"again"})");
        EXPECT_GT(IntOf(next.Result(), "turn").value_or(0), static_cast<int64_t>(turn));
    }

    TEST_F(AgentChatSessionTest, ASilentSidecarFailsARunningTurnAndIsNotConnected) {
        const uint32_t turn = StartTurn();
        now += AgentChatSession::kServiceTimeoutSeconds + 1.0;
        EXPECT_FALSE(session.IsServiceConnected());

        const ControlReply state = Call("agentchat_state");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "turn"), "state"), "Failed");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "turn"), "error"), "the sidecar went away");
        EXPECT_EQ(BoolOf(MemberOf(state.Result(), "service"), "connected"), Optional<bool>(false));
        EXPECT_TRUE(Stale(Report("agentchat_done", turn, R"("status":"ok")")));
    }

    TEST_F(AgentChatSessionTest, AQueuedTurnSurvivesASilentSidecar) {
        Call("agentchat_send", R"({"text":"x"})");
        now += AgentChatSession::kServiceTimeoutSeconds + 1.0;
        Call("agentchat_state");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Queued);
    }

    TEST_F(AgentChatSessionTest, AShutdownIsAnsweredOnceAndEndsTheTurn) {
        StartTurn();
        session.RequestSidecarStop();
        EXPECT_EQ(BoolOf(Call("agentchat_poll", kReadyPoll).Result(), "shutdown"), Optional<bool>(true));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_FALSE(session.IsServiceConnected());
        EXPECT_FALSE(Call("agentchat_poll", kReadyPoll).Result().Find("shutdown").has_value());
    }

    TEST_F(AgentChatSessionTest, ASidecarThatRestartedEndsTheTurnItDoesNotRunAtOnce) {
        const uint32_t turn = StartTurn();
        Report("agentchat_delta", turn, R"("text":"half")");
        ASSERT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        // The new process polls inside the silence timeout, so Refresh has not failed the turn
        now += 1.0;
        EXPECT_TRUE(Call("agentchat_poll", R"({"state":"ready","turn":0})").IsOk());
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_EQ(session.GetTurn().error, "the sidecar restarted");
        const ControlReply state = Call("agentchat_state");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "turn"), "state"), "Failed");
        EXPECT_EQ(StringOf(MemberOf(state.Result(), "turn"), "error"), "the sidecar restarted");
        EXPECT_TRUE(Stale(Report("agentchat_delta", turn, R"("text":"late")")));
        EXPECT_TRUE(Stale(Report("agentchat_done", turn, R"("status":"ok")")));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Failed) << "a late report of the dropped turn changes nothing";
    }

    TEST_F(AgentChatSessionTest, APollThatNamesAnotherTurnThanTheRunningOneEndsIt) {
        const uint32_t turn = StartTurn();
        Call("agentchat_poll", Format(R"({{"state":"busy","turn":{}}})", turn + 5));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_EQ(session.GetTurn().error, "the sidecar restarted");
    }

    TEST_F(AgentChatSessionTest, APollThatNamesTheRunningTurnOrNoTurnAtAllChangesNothing) {
        const uint32_t turn = StartTurn();
        Call("agentchat_poll", Format(R"({{"state":"busy","turn":{}}})", turn));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        Call("agentchat_poll", kReadyPoll);
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running) << "an older sidecar does not say which turn it runs";
        EXPECT_FALSE(Stale(Report("agentchat_done", turn, R"("status":"ok")")));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Done);

        Call("agentchat_poll", R"({"state":"ready","turn":0})");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Done) << "nothing runs on either side";
    }

    TEST_F(AgentChatSessionTest, TheTurnThatAPollHandsOverIsNotFailedByThatPoll) {
        Call("agentchat_poll", R"({"state":"ready","turn":0})");
        const ControlReply sent = Call("agentchat_send", R"({"text":"go"})");
        const uint32_t turn = static_cast<uint32_t>(IntOf(sent.Result(), "turn").value_or(0));

        const ControlReply poll = Call("agentchat_poll", R"({"state":"ready","turn":0})");
        ASSERT_TRUE(poll.IsOk());
        EXPECT_TRUE(poll.Result().Find("request").has_value());
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);

        Call("agentchat_poll", Format(R"({{"state":"busy","turn":{}}})", turn));
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);
    }

    TEST_F(AgentChatSessionTest, AWrongTurnInAPollIsRefusedAndTheStatusIsNotStored) {
        StartTurn();
        const uint64_t polls = session.GetPollCount();
        for (const StringView params : {R"({"state":"busy","turn":"7"})", R"({"state":"busy","turn":-1})", R"({"state":"busy","turn":1.5})", R"({"state":"busy","turn":null})"}) {
            const ControlReply reply = Call("agentchat_poll", params);
            EXPECT_EQ(reply.ErrorCode(), "invalid_params") << String(params).c_str();
        }
        EXPECT_EQ(session.GetPollCount(), polls);
        EXPECT_EQ(session.GetSidecar().state, AgentChatSidecarState::Ready);
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running);
    }

    TEST_F(AgentChatSessionTest, ATurnThatEndsLeavesNoToolRunning) {
        const uint32_t turn = StartTurn();
        Report("agentchat_tool", turn, R"("call":"c1","name":"scene_set","state":"running")");
        Report("agentchat_done", turn, R"("status":"failed","error":"boom")");
        EXPECT_EQ(session.GetTurn().error, "boom");
        ASSERT_EQ(session.GetMessages().size(), 2u);
        EXPECT_EQ(At(session.GetMessages()[1].tools, 0).state, AgentChatToolState::Failed);
    }

    TEST_F(AgentChatSessionTest, TheTranscriptDropsItsOldestMessagesWhole) {
        for (size_t round = 0; round < AgentChatSession::kMaxMessages; ++round) {
            const uint32_t turn = StartTurn(Format("q{}", round));
            Report("agentchat_delta", turn, R"("text":"a")");
            Report("agentchat_done", turn, R"("status":"ok")");
        }
        const Vector<AgentChatMessage>& messages = session.GetMessages();
        ASSERT_EQ(messages.size(), AgentChatSession::kMaxMessages);
        // Two messages a turn: what is kept starts at a user message of a later turn, not in the middle of an exchange
        EXPECT_EQ(messages.front().role, AgentChatRole::User);
        EXPECT_EQ(messages.front().text, Format("q{}", AgentChatSession::kMaxMessages / 2));
    }

    TEST_F(AgentChatSessionTest, ClientTextIsCutBetweenCharactersAndLosesControlCharacters) {
        const uint32_t turn = StartTurn();
        // Two-byte characters: a cut at an odd byte count would split one
        String longName = "\"";
        for (size_t i = 0; i < AgentChatSession::kMaxNameBytes; ++i) {
            longName += "\xC3\xA9";
        }
        longName += "\"";
        Report("agentchat_tool", turn, Format(R"("call":"c","name":{},"state":"running","summary":"a\u0007b\nc")", longName));

        const AgentChatToolCall& tool = At(At(session.GetMessages(), 1).tools, 0);
        EXPECT_EQ(tool.name.size(), AgentChatSession::kMaxNameBytes);
        EXPECT_EQ(tool.summary, "ab c");

        const String huge = Format(R"({{"turn":{},"text":"{}"}})", turn, String(AgentChatSession::kMaxMessageBytes + 100, 'x'));
        Call("agentchat_delta", huge);
        Call("agentchat_delta", huge);
        EXPECT_EQ(At(session.GetMessages(), 1).text.size(), AgentChatSession::kMaxMessageBytes);
    }

    TEST_F(AgentChatSessionTest, TheUsageOfADoneReportIsKeptAndAnswered) {
        const uint32_t turn = StartTurn();
        EXPECT_FALSE(Stale(Report("agentchat_done", turn, R"("status":"ok","usage":{"inputTokens":120,"outputTokens":34,"costUsd":0.0123,"other":true})")));

        const AgentChatUsage& usage = session.GetTurn().usage;
        EXPECT_EQ(usage.inputTokens, Optional<uint64_t>(120));
        EXPECT_EQ(usage.outputTokens, Optional<uint64_t>(34));
        ASSERT_TRUE(usage.costUsd.has_value());
        EXPECT_DOUBLE_EQ(*usage.costUsd, 0.0123);

        const ControlReply state = Call("agentchat_state");
        const JsonView answered = MemberOf(MemberOf(state.Result(), "turn"), "usage");
        EXPECT_EQ(IntOf(answered, "inputTokens"), Optional<int64_t>(120));
        EXPECT_EQ(IntOf(answered, "outputTokens"), Optional<int64_t>(34));
        EXPECT_DOUBLE_EQ(NumberOf(answered, "costUsd"), 0.0123);
    }

    TEST_F(AgentChatSessionTest, AMemberOfTheUsageThatWasNotReportedIsNotAnswered) {
        const uint32_t turn = StartTurn();
        Report("agentchat_done", turn, R"("status":"ok","usage":{"outputTokens":5})");

        const ControlReply state = Call("agentchat_state");
        const JsonView answered = MemberOf(MemberOf(state.Result(), "turn"), "usage");
        ASSERT_TRUE(answered.IsObject());
        EXPECT_EQ(IntOf(answered, "outputTokens"), Optional<int64_t>(5));
        EXPECT_FALSE(answered.Find("inputTokens").has_value());
        EXPECT_FALSE(answered.Find("costUsd").has_value());
    }

    TEST_F(AgentChatSessionTest, ATurnThatReportedNoUsageAnswersNone) {
        const uint32_t turn = StartTurn();
        Report("agentchat_done", turn, R"("status":"ok")");
        EXPECT_TRUE(session.GetTurn().usage.IsEmpty());
        const ControlReply state = Call("agentchat_state");
        EXPECT_FALSE(MemberOf(state.Result(), "turn").Find("usage").has_value());

        const uint32_t second = StartTurn();
        Report("agentchat_done", second, R"("status":"ok","usage":{})");
        EXPECT_TRUE(session.GetTurn().usage.IsEmpty()) << "an empty object says nothing";
    }

    TEST_F(AgentChatSessionTest, AStaleReportKeepsNoUsage) {
        const uint32_t turn = StartTurn();
        Report("agentchat_done", turn, R"("status":"ok")");
        EXPECT_TRUE(Stale(Report("agentchat_done", turn, R"("status":"ok","usage":{"inputTokens":9})")));
        EXPECT_TRUE(session.GetTurn().usage.IsEmpty());
    }

    TEST_F(AgentChatSessionTest, AWrongUsageIsRefusedBeforeStalenessAndLeavesTheTurnRunning) {
        const uint32_t turn = StartTurn();
        for (const char* usage : {"7", "null", "[]", R"({"inputTokens":-1})", R"({"inputTokens":1.5})", R"({"inputTokens":"3"})", R"({"outputTokens":true})", R"({"costUsd":-0.5})",
                                  R"({"costUsd":"1"})", R"({"costUsd":null})", R"({"outputTokens":1,"costUsd":1e999})"}) {
            const ControlReply reply = Report("agentchat_done", turn, Format(R"("status":"ok","usage":{})", usage));
            EXPECT_EQ(reply.ErrorCode(), "invalid_params") << usage;
            EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Running) << usage;
            EXPECT_TRUE(session.GetTurn().usage.IsEmpty()) << usage;
        }
        EXPECT_EQ(Report("agentchat_done", turn + 5, R"("status":"ok","usage":7)").ErrorCode(), "invalid_params") << "checked before staleness";
    }

    TEST_F(AgentChatSessionTest, AFailedOrCancelledTurnKeepsItsUsage) {
        const uint32_t failed = StartTurn();
        Report("agentchat_done", failed, R"("status":"failed","error":"x","usage":{"inputTokens":3})");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Failed);
        EXPECT_EQ(session.GetTurn().usage.inputTokens, Optional<uint64_t>(3));

        const uint32_t cancelled = StartTurn();
        Report("agentchat_done", cancelled, R"("status":"cancelled","usage":{"outputTokens":4})");
        EXPECT_EQ(session.GetTurn().state, AgentChatTurnState::Cancelled);
        EXPECT_EQ(session.GetTurn().usage.outputTokens, Optional<uint64_t>(4));
    }

    TEST_F(AgentChatSessionTest, SendAndClearDropTheUsage) {
        const uint32_t turn = StartTurn();
        Report("agentchat_done", turn, R"("status":"ok","usage":{"inputTokens":3})");
        ASSERT_TRUE(session.Send("again"));
        EXPECT_TRUE(session.GetTurn().usage.IsEmpty());

        Call("agentchat_poll", kReadyPoll);
        Report("agentchat_done", session.GetTurn().id, R"("status":"ok","usage":{"inputTokens":3})");
        ASSERT_TRUE(session.Clear());
        EXPECT_TRUE(session.GetTurn().usage.IsEmpty());
    }

}  // namespace BECore::Tests
