#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlJobsControl.h>
#include <BECore/Control/ControlService.h>
#include <Common/ControlTestSupport.h>
#include <Common/Wait.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// A kind over plain fields: the test starts and ends its operation by hand
        class FakeKind : public IControlJobKind {
        public:
            uint64_t operation = 0;
            bool running = false;
            ControlJobState outcome = ControlJobState::Succeeded;
            Optional<float> fraction;
            String text;
            String error;
            String result;
            Vector<ControlJobLine> lines;
            int cancels = 0;

            void Start() {
                ++operation;
                running = true;
                outcome = ControlJobState::Succeeded;
                lines.clear();
            }

            void End(ControlJobState state) {
                running = false;
                outcome = state;
            }

            uint64_t GetOperation() const override {
                return operation;
            }

            bool IsRunning() const override {
                return running;
            }

            void Read(ControlJobReading& reading) override {
                reading.state = running ? ControlJobState::Running : outcome;
                reading.fraction = fraction;
                reading.text = text;
                reading.error = error;
                reading.result = result;
            }

            ControlJobLineWindow ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) override {
                for (uint64_t n = from; n < lines.size() && out.size() < max; ++n) {
                    out.push_back(lines[static_cast<size_t>(n)]);
                }
                return {0, lines.size()};
            }

            void Cancel() override {
                ++cancels;
            }
        };

        class ControlJobsControlTest : public ::testing::Test {
        protected:
            void SetUp() override {
                RegisterControlBuiltins(service);
                RegisterJobsControl(service);
            }

            /// Starts the fake's operation as @p starter did and returns the job's id
            String StartJob(StringView starter = {}) {
                const uint64_t before = *service.Jobs().GetOperation("fake");
                fake.Start();
                IntrusivePtr<ControlClient> client;
                if (!starter.empty()) {
                    client = service.OpenLocalClient(starter);
                }
                return service.Jobs().Adopt("fake", client, before).value_or(String());
            }

            void Post(int64_t id, StringView method, StringView params = {}) {
                service.Post(MakeRequestText(id, method, params), [this](const String& text) { responses.emplace_back(StringView(text.c_str(), text.size())); });
            }

            static String IdParams(StringView id, StringView more = {}) {
                String params = Format(R"({{"id":"{}"{}}})", id, more);
                return params;
            }

            JsonView ResultOf(size_t index) const {
                return index < responses.size() ? responses[index].Result() : JsonView();
            }

            ControlService service;
            FakeKind fake;
            ControlJobKindHandle handle = service.Jobs().RegisterKind("fake", fake);
            Vector<ControlReply> responses;
        };

    }  // namespace

    TEST_F(ControlJobsControlTest, StatusOfARunningJobAnswersAtOnce) {
        const String id = StartJob("agent");
        fake.text = "step 2 of 5";
        fake.fraction = 0.5f;
        fake.lines.push_back({"first", ""});
        fake.lines.push_back({"oops", "error"});
        service.EndFrame();

        Post(1, "job_status", IdParams(id));
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);
        const JsonView result = ResultOf(0);
        EXPECT_EQ(StringOf(result, "state"), "running");
        EXPECT_EQ(StringOf(result, "id"), id);
        EXPECT_EQ(StringOf(result, "kind"), "fake");
        EXPECT_EQ(StringOf(result, "client"), "agent");
        EXPECT_EQ(StringOf(result, "text"), "step 2 of 5");
        EXPECT_DOUBLE_EQ(NumberOf(result, "fraction"), 0.5);
        EXPECT_EQ(NumberOf(result, "waited"), 0.0);
        EXPECT_EQ(IntOf(result, "logNext"), Optional<int64_t>(2));
        EXPECT_EQ(RawOf(result, "lines"), R"([{"n":0,"text":"first"},{"kind":"error","n":1,"text":"oops"}])");
        EXPECT_TRUE(RawOf(result, "result").empty());
    }

    TEST_F(ControlJobsControlTest, StatusOfAFinishedJobHasTheResultAndTheError) {
        const String id = StartJob();
        fake.result = R"({"folder":"out"})";
        fake.End(ControlJobState::Succeeded);
        service.EndFrame();

        Post(1, "job_status", IdParams(id));
        service.Drain();

        EXPECT_EQ(StringOf(ResultOf(0), "state"), "succeeded");
        EXPECT_EQ(RawOf(ResultOf(0), "result"), R"({"folder":"out"})");

        const String failedId = StartJob();
        fake.error = "disk full";
        fake.result.clear();
        fake.End(ControlJobState::Failed);
        service.EndFrame();
        Post(2, "job_status", IdParams(failedId));
        service.Drain();

        EXPECT_EQ(StringOf(ResultOf(1), "state"), "failed");
        EXPECT_EQ(StringOf(ResultOf(1), "error"), "disk full");
    }

    TEST_F(ControlJobsControlTest, WaitAnswersWhenTheJobEndsAndNotBefore) {
        const String id = StartJob();

        Post(1, "job_status", IdParams(id, R"(,"wait":20)"));
        service.Drain();
        service.EndFrame();
        EXPECT_TRUE(responses.empty());

        fake.End(ControlJobState::Succeeded);
        service.EndFrame();

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(StringOf(ResultOf(0), "state"), "succeeded");
        EXPECT_GE(NumberOf(ResultOf(0), "waited"), 0.0);
    }

    TEST_F(ControlJobsControlTest, WaitAnswersOnTheNextDrainWithNoFrameEndBetween) {
        const String id = StartJob();

        Post(1, "job_status", IdParams(id, R"(,"wait":20)"));
        service.Drain();
        EXPECT_TRUE(responses.empty());

        fake.End(ControlJobState::Succeeded);
        service.Drain();  // the manual clock runs no frame between steps: nobody called EndFrame to poll the job

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(StringOf(ResultOf(0), "state"), "succeeded");
    }

    TEST_F(ControlJobsControlTest, WaitAtItsLimitAnswersRunningAndHowLongItWaited) {
        const String id = StartJob();

        Post(1, "job_status", IdParams(id, R"(,"wait":0.05)"));
        service.Drain();
        EXPECT_TRUE(WaitUntil([this] {
            service.Drain();
            return !responses.empty();
        }));

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(StringOf(ResultOf(0), "state"), "running");
        EXPECT_GE(NumberOf(ResultOf(0), "waited"), 0.05);
    }

    TEST_F(ControlJobsControlTest, ARequestBehindAWaitingStatusIsAnsweredAtOnce) {
        const String id = StartJob();

        Post(1, "job_status", IdParams(id, R"(,"wait":20)"));
        Post(2, "ping");
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(responses[0].IdText(), "2");
        EXPECT_TRUE(service.HasPendingCall());
    }

    TEST_F(ControlJobsControlTest, WaitOnAJobThatEndedAnswersAtOnce) {
        const String id = StartJob();
        fake.End(ControlJobState::Cancelled);
        service.EndFrame();

        Post(1, "job_status", IdParams(id, R"(,"wait":20)"));
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);
        EXPECT_EQ(StringOf(ResultOf(0), "state"), "cancelled");
        EXPECT_EQ(NumberOf(ResultOf(0), "waited"), 0.0);
    }

    TEST_F(ControlJobsControlTest, SinceReadsOnlyTheNewLinesFromTheCursor) {
        const String id = StartJob();
        fake.lines.push_back({"one", ""});
        fake.lines.push_back({"two", ""});
        service.EndFrame();

        Post(1, "job_status", IdParams(id));
        service.Drain();
        const Optional<int64_t> cursor = IntOf(ResultOf(0), "logNext");
        ASSERT_EQ(cursor, Optional<int64_t>(2));

        fake.lines.push_back({"three", ""});
        service.EndFrame();
        Post(2, "job_status", IdParams(id, Format(R"(,"since":{})", *cursor)));
        service.Drain();

        EXPECT_EQ(RawOf(ResultOf(1), "lines"), R"([{"n":2,"text":"three"}])");
        EXPECT_EQ(IntOf(ResultOf(1), "logNext"), Optional<int64_t>(3));
        EXPECT_TRUE(RawOf(ResultOf(1), "truncated").empty());
    }

    TEST_F(ControlJobsControlTest, LinesBeforeTheKeptTailAreSaidToBeTruncated) {
        const String id = StartJob();
        for (size_t i = 0; i < kMaxJobKeptLines + 5; ++i) {
            fake.lines.push_back({Format("line {}", i), ""});
        }
        service.EndFrame();

        Post(1, "job_status", IdParams(id));
        service.Drain();

        EXPECT_EQ(BoolOf(ResultOf(0), "truncated"), Optional<bool>(true));
        EXPECT_EQ(IntOf(ResultOf(0), "logNext"), Optional<int64_t>(kMaxJobKeptLines + 5));
    }

    TEST_F(ControlJobsControlTest, AnUnknownJobAndBadParamsAreRefused) {
        Post(1, "job_status", R"({"id":"fake-99"})");
        Post(2, "job_status", "{}");
        Post(3, "job_status", R"({"id":"x","wait":-1})");
        Post(4, "job_status", R"({"id":"x","since":"3"})");
        Post(5, "job_cancel", R"({"id":"fake-99"})");
        service.Drain();

        ASSERT_EQ(responses.size(), 5u);
        EXPECT_EQ(responses[0].ErrorCode(), "unknown_job");
        EXPECT_EQ(responses[1].ErrorCode(), "invalid_params");
        EXPECT_EQ(responses[2].ErrorCode(), "invalid_params");
        EXPECT_EQ(responses[3].ErrorCode(), "invalid_params");
        EXPECT_EQ(responses[4].ErrorCode(), "unknown_job");
    }

    TEST_F(ControlJobsControlTest, CancelReachesTheKindOnceAndAJobThatEndedAnswersItsState) {
        const String id = StartJob();

        Post(1, "job_cancel", IdParams(id));
        Post(2, "job_cancel", IdParams(id));
        service.Drain();

        EXPECT_EQ(fake.cancels, 1);
        EXPECT_EQ(StringOf(ResultOf(0), "state"), "running");  // the panel needs frames to end

        fake.End(ControlJobState::Cancelled);
        service.EndFrame();
        Post(3, "job_cancel", IdParams(id));
        service.Drain();

        ASSERT_EQ(responses.size(), 3u);
        EXPECT_TRUE(responses[2].IsOk());
        EXPECT_EQ(StringOf(ResultOf(2), "state"), "cancelled");
        EXPECT_EQ(StringOf(ResultOf(2), "id"), id);
        EXPECT_EQ(fake.cancels, 1);
    }

    TEST_F(ControlJobsControlTest, ListHasTheRunningJobsFirstAndThenTheFinishedNewestFirst) {
        const String first = StartJob();
        fake.End(ControlJobState::Succeeded);
        service.EndFrame();
        const String second = StartJob();
        fake.End(ControlJobState::Failed);
        service.EndFrame();
        const String third = StartJob();

        Post(1, "job_list");
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);
        const String jobs = RawOf(ResultOf(0), "jobs");
        EXPECT_LT(jobs.find(third.c_str()), jobs.find(second.c_str()));
        EXPECT_LT(jobs.find(second.c_str()), jobs.find(first.c_str()));
    }

    TEST_F(ControlJobsControlTest, WaitInABatchIsRefused) {
        const String id = StartJob();

        Post(1, "batch", Format(R"({{"calls":[{{"method":"job_status","params":{{"id":"{}","wait":5}}}}]}})", id));
        service.Drain();

        ASSERT_EQ(responses.size(), 1u);  // the batch is no barrier either
        EXPECT_NE(responses[0].Text().find("invalid_params"), StringView::npos);
        EXPECT_FALSE(service.HasPendingCall());
    }

    TEST_F(ControlJobsControlTest, ANullSinceOrWaitIsOneLeftOut) {
        const String id = StartJob();

        Post(1, "job_status", IdParams(id, R"(,"since":null,"wait":null)"));
        service.Drain();

        EXPECT_EQ(StringOf(ResultOf(0), "state"), "running");
    }

}  // namespace BECore::Tests
