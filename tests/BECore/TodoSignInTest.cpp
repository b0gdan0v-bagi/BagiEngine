#include <Common/Printers.h>
#include <Common/TestText.h>
#include <Widgets/Todo/TodoSignIn.h>
#include <Widgets/Todo/TodoStoreTypes.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kSecret = "secret-of-the-flow-0123456789";
        constexpr StringView kToken = "token-of-the-person-abcdef";
        constexpr StringView kAddress = "https://todo.example.org";
        constexpr StringView kPage = "https://todo.example.org/login?code=ABCD-EFGH";

        /// A start answer whose members can be replaced one by one: an empty member is left out
        struct StartAnswer {
            String code = "\"ABCD-EFGH\"";
            String url = Format("\"{}\"", kPage);
            String secret = Format("\"{}\"", kSecret);
            String expiresIn = "600";
            String interval = "5";
            String extra;

            String Text() const {
                String text = "{";
                const auto add = [&](StringView key, const String& value) {
                    if (!value.empty()) {
                        text += Format("\"{}\":{},", key, value);
                    }
                };
                add("code", code);
                add("url", url);
                add("secret", secret);
                add("expiresIn", expiresIn);
                add("interval", interval);
                text += extra;
                text += "\"future\":[1]}";
                return text;
            }
        };

        String Quoted(StringView text) {
            return Format("\"{}\"", text);
        }

        String TokenAnswer(StringView token, StringView name) {
            return Format(R"({{"token":"{}","name":"{}"}})", token, name);
        }

        constexpr StringView kPending = R"({"status":"pending"})";

        void ExpectStartError(const String& body, StringView key) {
            const auto parsed = ParseTodoLoginStart(body);
            ASSERT_FALSE(parsed.has_value()) << body;
            EXPECT_TRUE(Contains(parsed.error(), key)) << parsed.error();
            EXPECT_FALSE(Contains(parsed.error(), kSecret)) << parsed.error();
            EXPECT_FALSE(Contains(parsed.error(), kPage)) << parsed.error();
        }

        // ---- the flow -------------------------------------------------------------------------------------------------------------

        constexpr double kStart = 100.0;

        /// A flow that has been started on kAddress and answered by @p answer at kStart
        TodoSignInFlow Started(const StartAnswer& answer = {}) {
            TodoSignInFlow flow;
            EXPECT_TRUE(flow.Begin(kAddress).has_value());
            flow.OnStarted(200, answer.Text(), kStart);
            return flow;
        }

        /// A flow that waits and whose poll is on its way
        TodoSignInFlow Polling() {
            TodoSignInFlow flow = Started();
            flow.OnPollSent();
            return flow;
        }

        void ExpectNoSecret(const TodoSignInFlow& flow) {
            EXPECT_FALSE(Contains(flow.GetText(), kSecret)) << flow.GetText();
            EXPECT_FALSE(Contains(flow.GetText(), kToken)) << flow.GetText();
            const String printed = Format("{}", flow);
            EXPECT_FALSE(Contains(printed, kSecret)) << printed;
            EXPECT_FALSE(Contains(printed, kToken)) << printed;
        }

    }  // namespace

    // ---- the two bodies ---------------------------------------------------------------------------------------------------------

    TEST(TodoSignInTest, StartBodyEscapesTheHost) {
        EXPECT_EQ(MakeTodoLoginStartBody("Bagi editor"), R"({"host":"Bagi editor"})");
        EXPECT_EQ(MakeTodoLoginStartBody("a\"b\\c\n"), R"({"host":"a\"b\\c\n"})");
    }

    TEST(TodoSignInTest, PollBodyCarriesTheSecretAndNothingElse) {
        EXPECT_EQ(MakeTodoLoginPollBody(TodoSecret(String(kSecret))), Format(R"({{"secret":"{}"}})", kSecret));
    }

    // ---- the start answer -------------------------------------------------------------------------------------------------------

    TEST(TodoSignInTest, StartAnswerIsRead) {
        const auto parsed = ParseTodoLoginStart(StartAnswer().Text());
        ASSERT_TRUE(parsed.has_value()) << parsed.error();
        EXPECT_EQ(parsed->code, "ABCD-EFGH");
        EXPECT_EQ(parsed->page, kPage);
        EXPECT_EQ(parsed->secret.Reveal(), kSecret);
        EXPECT_EQ(parsed->expiresIn, 600.0);
        EXPECT_EQ(parsed->interval, 5.0);
    }

    TEST(TodoSignInTest, StartAnswerSkipsABomAndTakesTheFirstOfTwoEqualKeys) {
        StartAnswer answer;
        answer.extra = R"("code":"SECOND",)";
        const auto parsed = ParseTodoLoginStart(String("\xEF\xBB\xBF") + answer.Text());
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(parsed->code, "ABCD-EFGH");
    }

    TEST(TodoSignInTest, StartAnswerIntervalIsClampedAndDefaulted) {
        const auto interval = [](StringView value) {
            StartAnswer answer;
            answer.interval = String(value);
            const auto parsed = ParseTodoLoginStart(answer.Text());
            EXPECT_TRUE(parsed.has_value());
            return parsed ? parsed->interval : -1.0;
        };
        EXPECT_EQ(interval(""), kTodoSignInDefaultIntervalSeconds);
        EXPECT_EQ(interval("\"5\""), kTodoSignInDefaultIntervalSeconds);
        EXPECT_EQ(interval("null"), kTodoSignInDefaultIntervalSeconds);
        EXPECT_EQ(interval("0"), kTodoSignInMinIntervalSeconds);
        EXPECT_EQ(interval("-4"), kTodoSignInMinIntervalSeconds);
        EXPECT_EQ(interval("500"), kTodoSignInMaxIntervalSeconds);
        EXPECT_EQ(interval("7"), 7.0);
    }

    TEST(TodoSignInTest, StartAnswerLifeIsClamped) {
        const auto life = [](StringView value) {
            StartAnswer answer;
            answer.expiresIn = String(value);
            const auto parsed = ParseTodoLoginStart(answer.Text());
            EXPECT_TRUE(parsed.has_value());
            return parsed ? parsed->expiresIn : -1.0;
        };
        EXPECT_EQ(life("1"), kTodoSignInMinLifeSeconds);
        EXPECT_EQ(life("100000"), kTodoSignInMaxLifeSeconds);
        EXPECT_EQ(life("300"), 300.0);
    }

    TEST(TodoSignInTest, StartAnswerNeedsEachKey) {
        {
            StartAnswer answer;
            answer.code.clear();
            ExpectStartError(answer.Text(), "code");
        }
        {
            StartAnswer answer;
            answer.url.clear();
            ExpectStartError(answer.Text(), "url");
        }
        {
            StartAnswer answer;
            answer.secret.clear();
            ExpectStartError(answer.Text(), "secret");
        }
        {
            StartAnswer answer;
            answer.expiresIn.clear();
            ExpectStartError(answer.Text(), "expiresIn");
        }
    }

    TEST(TodoSignInTest, StartAnswerRefusesAWrongType) {
        {
            StartAnswer answer;
            answer.code = "12345";
            ExpectStartError(answer.Text(), "code");
        }
        {
            StartAnswer answer;
            answer.url = "[\"https://todo.example.org\"]";
            ExpectStartError(answer.Text(), "url");
        }
        {
            StartAnswer answer;
            answer.secret = "42";
            ExpectStartError(answer.Text(), "secret");
        }
        {
            StartAnswer answer;
            answer.expiresIn = "\"600\"";
            ExpectStartError(answer.Text(), "expiresIn");
        }
    }

    TEST(TodoSignInTest, StartAnswerRefusesACodeOrSecretOverItsCapInsteadOfCuttingIt) {
        StartAnswer ok;
        ok.code = Quoted(String(kMaxTodoSignInCodeBytes, 'A'));
        ok.secret = Quoted(String(kMaxTodoTokenBytes, 's'));
        EXPECT_TRUE(ParseTodoLoginStart(ok.Text()).has_value());

        StartAnswer longCode;
        longCode.code = Quoted(String(kMaxTodoSignInCodeBytes + 1, 'A'));
        ExpectStartError(longCode.Text(), "code");

        StartAnswer longSecret;
        longSecret.secret = Quoted(String(kMaxTodoTokenBytes + 1, 's'));
        ExpectStartError(longSecret.Text(), "secret");
    }

    TEST(TodoSignInTest, StartAnswerRefusesACodeOrSecretThatIsNotPlainAscii) {
        for (const StringView code : {"\"\"", "\"AB CD\"", "\"AB\\tCD\"", "\"AB\\u0000\"", "\"\xD0\x96\xD0\x96\""}) {
            StartAnswer answer;
            answer.code = String(code);
            ExpectStartError(answer.Text(), "code");
        }
        for (const StringView secret : {"\"\"", "\"se cret\"", "\"se\\ncret\"", "\"s\xD0\x96\""}) {
            StartAnswer answer;
            answer.secret = String(secret);
            ExpectStartError(answer.Text(), "secret");
        }
    }

    TEST(TodoSignInTest, StartAnswerThatIsNoJsonObjectIsAnError) {
        for (const StringView body : {"", "not json", "[1,2]", "\"text\"", "{\"code\":"}) {
            const auto parsed = ParseTodoLoginStart(body);
            ASSERT_FALSE(parsed.has_value()) << String(body);
            EXPECT_FALSE(parsed.error().empty());
        }
    }

    // ---- the poll answer --------------------------------------------------------------------------------------------------------

    TEST(TodoSignInTest, PollPendingIsPending) {
        EXPECT_EQ(ParseTodoLoginPoll(200, kPending).kind, TodoLoginPollKind::Pending);
    }

    TEST(TodoSignInTest, PollTokenIsAllowed) {
        const TodoLoginPoll poll = ParseTodoLoginPoll(200, TokenAnswer(kToken, "Ada"));
        ASSERT_EQ(poll.kind, TodoLoginPollKind::Allowed);
        EXPECT_EQ(poll.token.Reveal(), kToken);
        EXPECT_EQ(poll.name, "Ada");
        EXPECT_TRUE(poll.text.empty());
    }

    TEST(TodoSignInTest, PollAnswerWithoutANameIsUnknown) {
        for (const String& body : {Format(R"({{"token":"{}"}})", kToken), Format(R"({{"token":"{}","name":""}})", kToken), Format(R"({{"token":"{}","name":7}})", kToken),
                                   Format(R"({{"token":"{}","name":" \n "}})", kToken)}) {
            const TodoLoginPoll poll = ParseTodoLoginPoll(200, body);
            ASSERT_EQ(poll.kind, TodoLoginPollKind::Allowed) << body;
            EXPECT_EQ(poll.name, kTodoSignInUnknownName) << body;
        }
    }

    TEST(TodoSignInTest, PollNameIsCutAtACharacterAndCleaned) {
        String longName;
        while (longName.size() < kMaxTodoLabelBytes - 1) {
            longName += "\xD0\x96";
        }
        const TodoLoginPoll cut = ParseTodoLoginPoll(200, TokenAnswer(kToken, longName));
        ASSERT_EQ(cut.kind, TodoLoginPollKind::Allowed);
        EXPECT_LE(cut.name.size(), kMaxTodoLabelBytes);
        EXPECT_EQ(cut.name.size() % 2, 0u) << "cut inside a two-byte character";

        const TodoLoginPoll cleaned = ParseTodoLoginPoll(200, TokenAnswer(kToken, "Ada\\nLovelace\\u0007"));
        ASSERT_EQ(cleaned.kind, TodoLoginPollKind::Allowed);
        EXPECT_EQ(cleaned.name, "Ada Lovelace");
    }

    TEST(TodoSignInTest, PollOkThatIsNeitherPendingNorATokenFails) {
        for (const StringView body :
             {"{}", R"({"status":"done"})", R"({"status":7})", R"({"token":""})", R"({"token":null})", R"({"token":5})", "[]", "", "<html>ok</html>", R"({"status":"Pending"})"}) {
            const TodoLoginPoll poll = ParseTodoLoginPoll(200, body);
            EXPECT_EQ(poll.kind, TodoLoginPollKind::Failed) << String(body);
            EXPECT_FALSE(poll.text.empty()) << String(body);
        }
    }

    TEST(TodoSignInTest, PollTokenWithABlankOrOverTheCapFails) {
        const TodoLoginPoll blank = ParseTodoLoginPoll(200, TokenAnswer("to ken", "Ada"));
        EXPECT_EQ(blank.kind, TodoLoginPollKind::Failed);
        EXPECT_TRUE(blank.token.Empty());
        const String huge(kMaxTodoTokenBytes + 1, 't');
        const TodoLoginPoll over = ParseTodoLoginPoll(200, TokenAnswer(huge, "Ada"));
        EXPECT_EQ(over.kind, TodoLoginPollKind::Failed);
        EXPECT_TRUE(over.token.Empty());
        EXPECT_FALSE(Contains(over.text, huge));
        EXPECT_EQ(ParseTodoLoginPoll(200, TokenAnswer(String(kMaxTodoTokenBytes, 't'), "Ada")).kind, TodoLoginPollKind::Allowed);
    }

    TEST(TodoSignInTest, PollRefusalCarriesTheStoresDetail) {
        const TodoLoginPoll poll = ParseTodoLoginPoll(403, R"({"detail":"the code was denied"})");
        EXPECT_EQ(poll.kind, TodoLoginPollKind::Failed);
        EXPECT_EQ(poll.text, "the code was denied");
        EXPECT_TRUE(poll.token.Empty());
    }

    TEST(TodoSignInTest, PollRefusalWithNoUsableDetailNamesTheStatus) {
        for (const StringView body : {"<html><body>Bad gateway</body></html>", "", "{}", "[1]"}) {
            const TodoLoginPoll poll = ParseTodoLoginPoll(502, body);
            EXPECT_EQ(poll.kind, TodoLoginPollKind::Failed);
            EXPECT_EQ(poll.text, "the store answered 502") << String(body);
        }
        EXPECT_EQ(ParseTodoLoginPoll(500, "{\"token\":\"abc\"}").kind, TodoLoginPollKind::Failed) << "a token under an error status is no sign-in";
    }

    TEST(TodoSignInTest, PollRefusalDetailIsBounded) {
        const String detail(kMaxTodoRefusalBytes * 4, 'x');
        const TodoLoginPoll poll = ParseTodoLoginPoll(400, Format(R"({{"detail":"{}"}})", detail));
        EXPECT_LE(poll.text.size(), kMaxTodoRefusalBytes);
    }

    // ---- the page rule ----------------------------------------------------------------------------------------------------------

    TEST(TodoSignInTest, PageOfTheStoresOwnOriginIsOpened) {
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org/login?code=1", kAddress), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org", kAddress), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("HTTPS://TODO.Example.ORG/x", kAddress), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org:8443/x", "https://todo.example.org:8443"), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("http://localhost:8000/login", "http://localhost:8000"), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("http://127.0.0.1:8000/login#x", "http://127.0.0.1:8000"), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("HTTP://LocalHost:8000/x", "http://localhost:8000"), TodoLoginPageTrust::Open);
        EXPECT_EQ(ClassifyTodoLoginPage("https://my_store.example.org:65535/x", "https://my_store.example.org:65535"), TodoLoginPageTrust::Open);
        // Past the authority a `@` or a backslash names no other host
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org/a@b\\c", kAddress), TodoLoginPageTrust::Open);
    }

    TEST(TodoSignInTest, PageOfAnotherOriginIsShownNotOpened) {
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org:8443/x", kAddress), TodoLoginPageTrust::Shown);
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org/x", "https://todo.example.org:8443"), TodoLoginPageTrust::Shown);
        EXPECT_EQ(ClassifyTodoLoginPage("https://login.example.org/x", kAddress), TodoLoginPageTrust::Shown);
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org.evil.org/x", kAddress), TodoLoginPageTrust::Shown);
        EXPECT_EQ(ClassifyTodoLoginPage("http://localhost:9000/x", "http://localhost:8000"), TodoLoginPageTrust::Shown);
        EXPECT_EQ(ClassifyTodoLoginPage("http://localhost:8000/x", kAddress), TodoLoginPageTrust::Shown);
        EXPECT_EQ(ClassifyTodoLoginPage("https://todo.example.org/x", ""), TodoLoginPageTrust::Shown);
    }

    TEST(TodoSignInTest, PageThatCannotBeTrustedIsNeitherShownNorOpened) {
        const String overCap = Format("https://todo.example.org/{}", String(kMaxTodoSignInPageBytes, 'a'));
        for (const StringView page : {"http://todo.example.org/login",
                                      "http://localhost.evil.org/x",
                                      "https://a@todo.example.org/x",
                                      "https://todo.example.org@evil.org/x",
                                      "https://todo.example.org\\@evil.org/x",
                                      "https://[::1]/x",
                                      "https://todo.example.org:99999/x",
                                      "https://todo.example.org:65536/x",
                                      "https://todo.example.org:0/x",
                                      "https://todo.example.org:/x",
                                      "https://t\xC3\xB6"
                                      "do.example.org/x",
                                      "https://todo.example.org/a b",
                                      "https://todo.example.org/\x01",
                                      "https://",
                                      "https:///x",
                                      "ftp://todo.example.org/x",
                                      "javascript:alert(1)",
                                      "file:///etc/passwd",
                                      "//todo.example.org/x",
                                      "todo.example.org/x",
                                      "",
                                      "https://todo.example.org/%0d"
                                      "\n",
                                      "https://tod%6f.example.org/x"}) {
            EXPECT_EQ(ClassifyTodoLoginPage(page, kAddress), TodoLoginPageTrust::Hidden) << String(page);
        }
        EXPECT_EQ(ClassifyTodoLoginPage(overCap, kAddress), TodoLoginPageTrust::Hidden);
        EXPECT_EQ(ClassifyTodoLoginPage("http://todo.example.org/login", "https://todo.example.org"), TodoLoginPageTrust::Hidden);
    }

    // ---- the flow ---------------------------------------------------------------------------------------------------------------

    TEST(TodoSignInTest, FlowHappyPath) {
        TodoSignInFlow flow;
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Idle);
        ASSERT_TRUE(flow.Begin(" HTTPS://Todo.Example.org/ ").has_value());
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Starting);
        EXPECT_EQ(flow.GetAddress(), kAddress);
        EXPECT_TRUE(flow.GetCode().empty());
        EXPECT_FALSE(flow.ShouldPoll(kStart + 1000));

        uint32_t version = flow.GetVersion();
        flow.OnStarted(200, StartAnswer().Text(), kStart);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Waiting);
        EXPECT_NE(flow.GetVersion(), version);
        EXPECT_EQ(flow.GetCode(), "ABCD-EFGH");
        EXPECT_EQ(flow.GetPage(), kPage);
        EXPECT_TRUE(flow.ShouldOpenPage());
        EXPECT_EQ(flow.NextPollAt(), kStart + 5);
        EXPECT_EQ(flow.MakePollBody(), MakeTodoLoginPollBody(TodoSecret(String(kSecret))));

        flow.OnPageOpened();
        EXPECT_FALSE(flow.ShouldOpenPage());

        EXPECT_FALSE(flow.ShouldPoll(kStart + 4.9));
        EXPECT_TRUE(flow.ShouldPoll(kStart + 5));
        flow.OnPollSent();
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Polling);
        EXPECT_FALSE(flow.ShouldPoll(kStart + 6));
        EXPECT_EQ(flow.MakePollBody(), MakeTodoLoginPollBody(TodoSecret(String(kSecret))));

        flow.OnPolled(200, kPending, kStart + 5.5);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Waiting);
        EXPECT_EQ(flow.NextPollAt(), kStart + 10.5);
        EXPECT_FALSE(flow.ShouldPoll(kStart + 10));
        EXPECT_TRUE(flow.ShouldPoll(kStart + 10.5));
        flow.OnPollSent();

        version = flow.GetVersion();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 11);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Done);
        EXPECT_NE(flow.GetVersion(), version);
        EXPECT_EQ(flow.GetText(), "Signed in as Ada.");
        EXPECT_TRUE(flow.GetCode().empty());
        EXPECT_TRUE(flow.GetPage().empty());
        EXPECT_TRUE(flow.MakePollBody().empty()) << "the secret is dropped once the flow leaves Waiting and Polling";
        ExpectNoSecret(flow);

        const Optional<TodoLogin> login = flow.TakeLogin();
        ASSERT_TRUE(login.has_value());
        EXPECT_EQ(login->url, kAddress);
        EXPECT_EQ(login->token.Reveal(), kToken);
        EXPECT_EQ(login->name, "Ada");
        EXPECT_FALSE(flow.TakeLogin().has_value());
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Done);
        ExpectNoSecret(flow);
    }

    TEST(TodoSignInTest, FlowDoesNotStartAgainstAnIpv6Address) {
        TodoSignInFlow flow;
        const auto begun = flow.Begin("https://[::1]:9000");
        ASSERT_FALSE(begun.has_value());
        EXPECT_EQ(begun.error(), kTodoIpv6Refusal);
    }

    TEST(TodoSignInTest, FlowReadsTheIntervalOfTheAnswer) {
        StartAnswer answer;
        answer.interval = "0";
        TodoSignInFlow flow = Started(answer);
        EXPECT_EQ(flow.NextPollAt(), kStart + kTodoSignInMinIntervalSeconds);
        answer.interval.clear();
        TodoSignInFlow other = Started(answer);
        EXPECT_EQ(other.NextPollAt(), kStart + kTodoSignInDefaultIntervalSeconds);
    }

    TEST(TodoSignInTest, FlowWithAPageOfAnotherOriginShowsItAndDoesNotOpenIt) {
        StartAnswer answer;
        answer.url = "\"https://login.example.org/x\"";
        const TodoSignInFlow flow = Started(answer);
        ASSERT_EQ(flow.GetPhase(), TodoSignInPhase::Waiting);
        EXPECT_EQ(flow.GetPage(), "https://login.example.org/x");
        EXPECT_FALSE(flow.ShouldOpenPage());
        EXPECT_EQ(flow.GetCode(), "ABCD-EFGH");
    }

    TEST(TodoSignInTest, FlowWithAPageThatIsNotTrustedKeepsTheCodeAndSaysSo) {
        for (const StringView page : {"\"http://evil.example.org/x\"", "\"\"", "\"javascript:alert(1)\""}) {
            StartAnswer answer;
            answer.url = String(page);
            const TodoSignInFlow flow = Started(answer);
            ASSERT_EQ(flow.GetPhase(), TodoSignInPhase::Waiting) << String(page);
            EXPECT_TRUE(flow.GetPage().empty());
            EXPECT_FALSE(flow.ShouldOpenPage());
            EXPECT_EQ(flow.GetCode(), "ABCD-EFGH");
            EXPECT_TRUE(Contains(flow.GetText(), "not trusted")) << flow.GetText();
        }
    }

    TEST(TodoSignInTest, FlowEndsWhenTheCodeExpires) {
        TodoSignInFlow flow = Started();
        flow.Expire(kStart + 599.9);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Waiting);
        EXPECT_TRUE(flow.ShouldPoll(kStart + 599.9));
        EXPECT_FALSE(flow.ShouldPoll(kStart + 600)) << "no poll once the code is over";
        flow.Expire(kStart + 600);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(flow.GetText(), "expired")) << flow.GetText();
        EXPECT_TRUE(flow.GetCode().empty());
        EXPECT_TRUE(flow.MakePollBody().empty());
        ExpectNoSecret(flow);
    }

    TEST(TodoSignInTest, FlowExpiresOverAPendingAnswerThatComesLate) {
        TodoSignInFlow flow = Polling();
        flow.Expire(kStart + 1000);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Polling) << "the poll on its way is answered first";
        flow.OnPolled(200, kPending, kStart + 1000);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(flow.GetText(), "expired"));
    }

    TEST(TodoSignInTest, FlowTakesATokenThatArrivesJustBeforeTheEnd) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 1000);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Done);
    }

    TEST(TodoSignInTest, FlowEndsOnACancelAndIgnoresAnAnswerThatComesAfter) {
        TodoSignInFlow flow = Polling();
        flow.Cancel();
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Cancelled);
        EXPECT_TRUE(flow.GetCode().empty());
        EXPECT_TRUE(flow.MakePollBody().empty());
        const uint32_t version = flow.GetVersion();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 6);
        flow.OnStarted(200, StartAnswer().Text(), kStart + 6);
        flow.OnPollSent();
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Cancelled);
        EXPECT_EQ(flow.GetVersion(), version);
        EXPECT_FALSE(flow.TakeLogin().has_value());
        EXPECT_FALSE(flow.ShouldPoll(kStart + 6));
    }

    TEST(TodoSignInTest, CancelChangesNothingOnceTheFlowIsOver) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 6);
        flow.Cancel();
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Done);
        EXPECT_TRUE(flow.TakeLogin().has_value()) << "a token that was issued is not thrown away by a late Cancel";
        TodoSignInFlow idle;
        idle.Cancel();
        EXPECT_EQ(idle.GetPhase(), TodoSignInPhase::Idle);
    }

    TEST(TodoSignInTest, FlowEndsOnATransportFailure) {
        for (const TodoSignInPhase phase : {TodoSignInPhase::Starting, TodoSignInPhase::Waiting, TodoSignInPhase::Polling}) {
            TodoSignInFlow flow;
            ASSERT_TRUE(flow.Begin(kAddress).has_value());
            if (phase != TodoSignInPhase::Starting) {
                flow.OnStarted(200, StartAnswer().Text(), kStart);
            }
            if (phase == TodoSignInPhase::Polling) {
                flow.OnPollSent();
            }
            flow.OnTransportFailure("no route to the store");
            EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
            EXPECT_TRUE(Contains(flow.GetText(), "no route to the store")) << flow.GetText();
            EXPECT_TRUE(flow.MakePollBody().empty());
        }
        TodoSignInFlow silent;
        ASSERT_TRUE(silent.Begin(kAddress).has_value());
        silent.OnTransportFailure("");
        EXPECT_EQ(silent.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(silent.GetText(), "did not answer")) << silent.GetText();
    }

    TEST(TodoSignInTest, TransportFailureOfAFlowThatIsNotRunningChangesNothing) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 6);
        flow.OnTransportFailure("late");
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Done);
    }

    TEST(TodoSignInTest, BeginIsRefusedWhileAFlowRunsAndAllowedAfterItEnds) {
        TodoSignInFlow flow;
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        EXPECT_FALSE(flow.Begin(kAddress).has_value());
        flow.OnStarted(200, StartAnswer().Text(), kStart);
        EXPECT_FALSE(flow.Begin(kAddress).has_value());
        flow.OnPollSent();
        EXPECT_FALSE(flow.Begin(kAddress).has_value());
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Polling);
        EXPECT_FALSE(flow.MakePollBody().empty());

        flow.Cancel();
        ASSERT_TRUE(flow.Begin("http://localhost:8000").has_value());
        EXPECT_EQ(flow.GetAddress(), "http://localhost:8000");
        EXPECT_TRUE(flow.GetCode().empty());
    }

    TEST(TodoSignInTest, BeginRefusesAnAddressTheSignInRuleRefuses) {
        TodoSignInFlow flow;
        for (const StringView address : {"", "todo.example.org", "http://todo.example.org", "https://todo.example.org/path", "https://a@todo.example.org"}) {
            const auto begun = flow.Begin(address);
            EXPECT_FALSE(begun.has_value()) << String(address);
            EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Idle);
        }
    }

    TEST(TodoSignInTest, NewBeginDropsAnIssuedTokenNobodyTook) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 6);
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        EXPECT_FALSE(flow.TakeLogin().has_value());
    }

    TEST(TodoSignInTest, StartRefusalShowsTheStoresDetail) {
        TodoSignInFlow flow;
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        flow.OnStarted(403, R"({"detail":"sign-in is switched off"})", kStart);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(flow.GetText(), "sign-in is switched off")) << flow.GetText();
    }

    TEST(TodoSignInTest, StartFailureWithAPageOfHtmlNamesTheStatusOnly) {
        TodoSignInFlow flow;
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        flow.OnStarted(502, "<html><body>Bad gateway <script>x()</script></body></html>", kStart);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(flow.GetText(), "502")) << flow.GetText();
        EXPECT_FALSE(Contains(flow.GetText(), "html"));
    }

    TEST(TodoSignInTest, StartAnswerThatDoesNotParseEndsTheFlowWithoutQuotingIt) {
        StartAnswer answer;
        answer.code.clear();
        TodoSignInFlow flow;
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        flow.OnStarted(200, answer.Text(), kStart);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(flow.GetCode().empty());
        ExpectNoSecret(flow);
    }

    TEST(TodoSignInTest, PollFailureEndsTheFlowWithTheStoresDetail) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(403, R"({"detail":"the code was denied"})", kStart + 6);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(flow.GetText(), "the code was denied")) << flow.GetText();
        EXPECT_FALSE(flow.TakeLogin().has_value());
    }

    TEST(TodoSignInTest, PollOkWithGarbageEndsTheFlowAtOnce) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(200, "<html>proxy</html>", kStart + 6);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_FALSE(flow.ShouldPoll(kStart + 7));
    }

    TEST(TodoSignInTest, ATextOfTheStoreThatHoldsTheSecretIsNeverShown) {
        TodoSignInFlow flow = Polling();
        flow.OnPolled(403, Format(R"({{"detail":"unknown secret {}"}})", kSecret), kStart + 6);
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_FALSE(flow.GetText().empty());
        ExpectNoSecret(flow);

        TodoSignInFlow transport = Polling();
        transport.OnTransportFailure(Format("could not send {}", kSecret));
        EXPECT_EQ(transport.GetPhase(), TodoSignInPhase::Failed);
        ExpectNoSecret(transport);
    }

    TEST(TodoSignInTest, FormattedFlowAndCodeNeverShowTheSecret) {
        TodoSignInFlow flow = Started();
        ExpectNoSecret(flow);
        EXPECT_TRUE(Contains(Format("{}", flow), "<token>"));

        const auto parsed = ParseTodoLoginStart(StartAnswer().Text());
        ASSERT_TRUE(parsed.has_value());
        const String printed = Format("{}", *parsed);
        EXPECT_FALSE(Contains(printed, kSecret)) << printed;
        EXPECT_TRUE(Contains(printed, "<token>")) << printed;
    }

    TEST(TodoSignInTest, PollIsOnlyDueInWaiting) {
        TodoSignInFlow flow;
        EXPECT_FALSE(flow.ShouldPoll(kStart));
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        EXPECT_FALSE(flow.ShouldPoll(kStart + 1000));
        flow.OnPollSent();
        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Starting) << "a poll cannot be sent before the code is known";
    }

    TEST(TodoSignInTest, ATokenThatCouldNotBeSavedEndsTheFlowWithoutKeepingIt) {
        TodoSignInFlow flow = Started(StartAnswer());
        flow.OnPollSent();
        flow.OnPolled(200, TokenAnswer(kToken, "Ada"), kStart + 5);
        ASSERT_EQ(flow.GetPhase(), TodoSignInPhase::Done);
        ASSERT_TRUE(flow.TakeLogin().has_value());

        flow.OnSaveFailed("todo-login.json could not be written");

        EXPECT_EQ(flow.GetPhase(), TodoSignInPhase::Failed);
        EXPECT_TRUE(Contains(flow.GetText(), "could not be saved")) << flow.GetText();
        EXPECT_TRUE(Contains(flow.GetText(), "todo-login.json")) << flow.GetText();
        EXPECT_FALSE(flow.TakeLogin().has_value());
        ExpectNoSecret(flow);

        TodoSignInFlow idle;
        idle.OnSaveFailed("x");
        EXPECT_EQ(idle.GetPhase(), TodoSignInPhase::Idle);
    }

    TEST(TodoSignInTest, VersionMovesOnEveryChangeOfTheView) {
        TodoSignInFlow flow;
        Vector<uint32_t> seen{flow.GetVersion()};
        ASSERT_TRUE(flow.Begin(kAddress).has_value());
        seen.push_back(flow.GetVersion());
        flow.OnStarted(200, StartAnswer().Text(), kStart);
        seen.push_back(flow.GetVersion());
        flow.OnPollSent();
        seen.push_back(flow.GetVersion());
        flow.Cancel();
        seen.push_back(flow.GetVersion());
        for (size_t i = 1; i < seen.size(); ++i) {
            EXPECT_NE(seen[i], seen[i - 1]) << i;
        }
        const uint32_t settled = flow.GetVersion();
        flow.Cancel();
        flow.Expire(kStart + 1e6);
        flow.OnPageOpened();
        EXPECT_EQ(flow.GetVersion(), settled);
    }

}  // namespace BECore::Tests
