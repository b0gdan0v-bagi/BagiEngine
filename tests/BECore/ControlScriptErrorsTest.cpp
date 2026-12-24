// The script errors and warnings in the answers of the control calls after which the app may have run (Control/ControlScriptErrors)

#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlLog.h>
#include <BECore/Control/ControlScriptErrors.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Logger/LogSite.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kCategory = "FakeScripts";
        constexpr const char* kScriptFile = "src/Modules/FakeScripts/Host.cpp";
        constexpr const char* kOtherFile = "src/Modules/Other/Other.cpp";

        /// Logged and not flushed: an answer has to flush it itself
        void ScriptError(StringView message, const char* file = kScriptFile, LogLevel level = LogLevel::Error) {
            LogEvent::Emit(level, message, LogSite{file, 1});
        }

        class ControlScriptErrorsTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                LogEvent::Flush();  // lines that an earlier test of this process left in the ring buffer are not this test's
                RegisterControlBuiltins(_service);
                _service.SetScriptErrorCategory(kCategory);
                Register("move", /*movesApp=*/true, [](ControlCall& call) { call.ReplyEmpty(); });
                Register("read", /*movesApp=*/false, [](ControlCall& call) { call.ReplyEmpty(); });
            }

            void Register(StringView method, bool movesApp, ControlService::Handler handler) {
                _service.RegisterHandler(method, std::move(handler));
                _service.DescribeMethod(method, {String("test"), {}, /*quiet=*/true, movesApp});
            }

            /// The request of @p method from @p client, its answer added to _replies when it comes
            void Post(StringView method, const IntrusivePtr<ControlClient>& client, StringView params = {}) {
                _service.Post(MakeRequestText(1, method, params), [this](const String& reply) { _replies.push_back(reply); }, client);
            }

            /// Post() and a drain: the whole answer of a call that waits for no frame
            String Call(StringView method, const IntrusivePtr<ControlClient>& client) {
                _replies.clear();
                Post(method, client);
                _service.Drain();
                return _replies.empty() ? String() : _replies.back();
            }

            static String ErrorsOf(const String& reply) {
                return RawOf(ControlReply(reply).Result(), "scriptErrors");
            }

            static String WarningsOf(const String& reply) {
                return RawOf(ControlReply(reply).Result(), "scriptWarnings");
            }

            ControlService _service;
            IntrusivePtr<ControlClient> _client = _service.OpenLocalClient("one");
            Vector<String> _replies;
        };

    }  // namespace

    TEST_F(ControlScriptErrorsTest, TheNextMovingCallOfEachClientTellsAnErrorOnce) {
        const IntrusivePtr<ControlClient> other = _service.OpenLocalClient("two");
        const String clean = R"({"id":1,"ok":true,"result":{}})";
        EXPECT_EQ(Call("move", _client), clean);

        ScriptError("boom \"here\"\nstack traceback:\n  more");
        ScriptError("of another module", kOtherFile);

        // A read and a refused call neither tell it nor take it
        EXPECT_EQ(Call("read", _client), clean);
        Register("refused", /*movesApp=*/true, [](ControlCall& call) { call.Fail(ControlErrors::kInvalidParams, "no"); });
        EXPECT_EQ(Call("refused", _client).find("scriptErrors"), String::npos);

        const String told = R"({"id":1,"ok":true,"result":{"scriptErrors":["boom \"here\""]}})";
        EXPECT_EQ(Call("move", _client), told);
        EXPECT_EQ(Call("move", _client), clean);
        EXPECT_EQ(Call("move", other), told);
        EXPECT_EQ(Call("move", other), clean);
    }

    TEST_F(ControlScriptErrorsTest, AWarningIsToldApartFromTheErrorsAndOnce) {
        EXPECT_EQ(ErrorsOf(Call("move", _client)), "");
        const uint64_t mark = _service.GetScriptErrorMark();

        ScriptError("careful\nmore", kScriptFile, LogLevel::Warning);
        ScriptError("of another module", kOtherFile, LogLevel::Warning);
        EXPECT_FALSE(_service.HasScriptErrorsSince(mark)) << "a warning stops no input_play";
        EXPECT_EQ(Call("move", _client), R"({"id":1,"ok":true,"result":{"scriptWarnings":["careful"]}})");
        EXPECT_EQ(Call("move", _client), R"({"id":1,"ok":true,"result":{}})");

        ScriptError("again", kScriptFile, LogLevel::Warning);
        ScriptError("boom");
        EXPECT_EQ(Call("move", _client), R"({"id":1,"ok":true,"result":{"scriptErrors":["boom"],"scriptWarnings":["again"]}})");
    }

    TEST_F(ControlScriptErrorsTest, TheWarningsHaveACapOfTheirOwn) {
        for (size_t i = 0; i < kMaxAnswerScriptErrors + 1; ++i) {
            ScriptError(Format("warning {}", i), kScriptFile, LogLevel::Warning);
        }
        ScriptError("boom");

        const ControlReply reply(Call("move", _client));

        EXPECT_EQ(IntOf(reply.Result(), "moreScriptWarnings"), Optional<int64_t>(1));
        EXPECT_EQ(IntOf(reply.Result(), "moreScriptErrors"), Optional<int64_t>());
        EXPECT_EQ(RawOf(reply.Result(), "scriptErrors"), R"(["boom"])");
        EXPECT_TRUE(StringView(RawOf(reply.Result(), "scriptWarnings")).starts_with(R"(["warning 1",)"));
    }

    TEST_F(ControlScriptErrorsTest, ACallWithNoClientOrAServiceWithNoCategoryCarriesNone) {
        ScriptError("boom");
        EXPECT_EQ(ErrorsOf(Call("move", {})), "");

        _service.SetScriptErrorCategory({});
        EXPECT_EQ(ErrorsOf(Call("move", _client)), "");
    }

    TEST_F(ControlScriptErrorsTest, AnErrorOfTheCallItselfStandsAfterTheMembersOfItsAnswer) {
        Register("fail_inside", /*movesApp=*/true, [](ControlCall& call) {
            ScriptError("handler failed");
            call.Reply([](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("consumed", true);
                writer.EndObject();
            });
        });

        EXPECT_EQ(Call("fail_inside", _client), R"({"id":1,"ok":true,"result":{"consumed":true,"scriptErrors":["handler failed"]}})");
    }

    TEST_F(ControlScriptErrorsTest, TheNewestAreKeptAndCutAndTheOlderOnesCounted) {
        constexpr size_t kExtra = 2;
        for (size_t i = 0; i < kMaxAnswerScriptErrors + kExtra; ++i) {
            ScriptError(Format("error {}", i));
        }
        // A two byte character across the limit: the cut goes before it
        const String head(kMaxScriptErrorBytes - 1, 'x');
        ScriptError(Format("{}\xc3\xa9 tail", head));

        const ControlReply reply(Call("move", _client));

        EXPECT_EQ(IntOf(reply.Result(), "moreScriptErrors"), Optional<int64_t>(kExtra + 1));
        Vector<String> messages;
        for (const JsonView message : MemberOf(reply.Result(), "scriptErrors").Items()) {
            message.ReadText(messages.emplace_back());
        }
        ASSERT_EQ(messages.size(), kMaxAnswerScriptErrors);
        EXPECT_EQ(messages.front(), Format("error {}", kExtra + 1));
        EXPECT_EQ(messages.back(), head);
    }

    TEST_F(ControlScriptErrorsTest, ADeferredStepTellsTheErrorsOfItsFrames) {
        Post("step", _client, R"({"frames":2})");
        _service.Drain();
        _service.EndFrame();
        ScriptError("in a frame of the step");
        ASSERT_TRUE(_replies.empty());
        _service.EndFrame();

        ASSERT_EQ(_replies.size(), 1U);
        EXPECT_EQ(ErrorsOf(_replies.back()), R"(["in a frame of the step"])");
    }

    TEST_F(ControlScriptErrorsTest, ABatchTellsTheErrorsOfItsCallsInItsOwnAnswer) {
        Post("batch", _client, R"({"calls":[{"method":"step"},{"method":"move"}]})");
        _service.Drain();
        ScriptError("in the step of the batch");
        _service.EndFrame();

        ASSERT_EQ(_replies.size(), 1U);
        const ControlReply reply(_replies.back());
        EXPECT_EQ(RawOf(reply.Result(), "scriptErrors"), R"(["in the step of the batch"])");
        for (const JsonView row : MemberOf(reply.Result(), "results").Items()) {
            EXPECT_EQ(RawOf(MemberOf(row, "result"), "scriptErrors"), "");
        }
    }

}  // namespace BECore::Tests
