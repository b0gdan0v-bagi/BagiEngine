#include <BECore/Control/ControlJobs.h>
#include <BECore/Control/ControlService.h>
#include <Common/LogRecorder.h>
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
            uint64_t dropped = 0;
            int cancels = 0;
            bool endsInCancel = false;

            void Start() {
                ++operation;
                running = true;
                outcome = ControlJobState::Succeeded;
                lines.clear();
                dropped = 0;
            }

            void End(ControlJobState state) {
                running = false;
                outcome = state;
            }

            void Print(StringView line, StringView kind = {}) {
                lines.push_back({String(line), String(kind)});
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
                const uint64_t start = std::max(from, dropped);
                for (uint64_t n = start; n < dropped + lines.size() && out.size() < max; ++n) {
                    out.push_back(lines[static_cast<size_t>(n - dropped)]);
                }
                return {dropped, dropped + lines.size()};
            }

            void Cancel() override {
                ++cancels;
                if (endsInCancel) {
                    End(ControlJobState::Cancelled);
                }
            }
        };

        class ControlJobsTest : public ::testing::Test {
        protected:
            /// Starts the fake's operation and adopts it for @p starter
            Optional<String> StartAndAdopt(FakeKind& kind, StringView name, IntrusivePtr<ControlClient> starter = {}) {
                const uint64_t before = *jobs.GetOperation(name);
                kind.Start();
                return jobs.Adopt(name, std::move(starter), before);
            }

            ControlService service;
            ControlJobs& jobs = service.Jobs();
            FakeKind fake;
            ControlJobKindHandle handle = jobs.RegisterKind("fake", fake);
        };

    }  // namespace

    TEST_F(ControlJobsTest, AJobIsMadeOnlyForAnOperationThatStartedAfterTheSerialWasRead) {
        const uint64_t before = *jobs.GetOperation("fake");

        EXPECT_FALSE(jobs.Adopt("fake", {}, before).has_value());  // the panel took nothing
        EXPECT_FALSE(jobs.Adopt("nothing", {}, 0).has_value());
        EXPECT_FALSE(jobs.GetOperation("nothing").has_value());

        fake.Start();
        const Optional<String> id = jobs.Adopt("fake", {}, before);
        ASSERT_TRUE(id.has_value());
        EXPECT_EQ(*id, "fake-1");

        EXPECT_FALSE(jobs.Adopt("fake", {}, fake.operation).has_value());  // a second start refused by the panel: the serial stays where it was read
    }

    TEST_F(ControlJobsTest, OneOperationHasOneJobWhoeverAsks) {
        const Optional<String> first = StartAndAdopt(fake, "fake");
        const Optional<String> again = jobs.Adopt("fake", {}, 0);

        ASSERT_TRUE(first.has_value());
        EXPECT_EQ(again, first);
        EXPECT_EQ(jobs.List().size(), 1u);
    }

    TEST_F(ControlJobsTest, IdsCountOnAcrossKindsAndAreNotReused) {
        FakeKind other;
        const ControlJobKindHandle otherHandle = jobs.RegisterKind("other", other);

        EXPECT_EQ(StartAndAdopt(fake, "fake"), "fake-1");
        fake.End(ControlJobState::Succeeded);
        jobs.Poll();
        EXPECT_EQ(StartAndAdopt(other, "other"), "other-2");
        EXPECT_EQ(StartAndAdopt(fake, "fake"), "fake-3");  // the first fake job ended: its id is not given again
    }

    TEST_F(ControlJobsTest, AJobFollowsItsOperationToSucceeded) {
        fake.text = "step 1";
        fake.fraction = 0.25f;
        const Optional<String> id = StartAndAdopt(fake, "fake");
        ASSERT_TRUE(id.has_value());

        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Running);
        EXPECT_EQ(job->GetReading().text, "step 1");
        ASSERT_TRUE(job->GetReading().fraction.has_value());
        EXPECT_FLOAT_EQ(*job->GetReading().fraction, 0.25f);

        fake.text = "done";
        fake.result = R"({"folder":"out"})";
        fake.End(ControlJobState::Succeeded);
        jobs.Poll();

        EXPECT_EQ(job->GetState(), ControlJobState::Succeeded);
        EXPECT_EQ(job->GetReading().text, "done");
        EXPECT_EQ(job->GetReading().result, R"({"folder":"out"})");
    }

    TEST_F(ControlJobsTest, AJobEndsFailedWithTheReasonAndCancelledWhenTheKindSaysSo) {
        const Optional<String> failed = StartAndAdopt(fake, "fake");
        fake.error = "the build broke";
        fake.End(ControlJobState::Failed);
        jobs.Poll();
        const Optional<String> cancelled = StartAndAdopt(fake, "fake");
        fake.error.clear();
        fake.End(ControlJobState::Cancelled);
        jobs.Poll();

        EXPECT_EQ(jobs.Find(*failed)->GetState(), ControlJobState::Failed);
        EXPECT_EQ(jobs.Find(*failed)->GetReading().error, "the build broke");
        EXPECT_EQ(jobs.Find(*cancelled)->GetState(), ControlJobState::Cancelled);
    }

    TEST_F(ControlJobsTest, ARunningKindThatSaysNothingElseEndsFailedNotRunningForEver) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        fake.running = false;
        fake.outcome = ControlJobState::Running;  // the kind ended it and did not say how
        jobs.Poll();

        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Failed);
        EXPECT_FALSE(jobs.Find(*id)->GetReading().error.empty());
    }

    TEST_F(ControlJobsTest, TheFinalReadingAndTheTailStayAfterTheKindStartedAgain) {
        const Optional<String> old = StartAndAdopt(fake, "fake");
        fake.Print("compiling");
        fake.Print("linked", "step");
        fake.text = "first run";
        fake.End(ControlJobState::Succeeded);
        jobs.Poll();

        const Optional<String> next = StartAndAdopt(fake, "fake");
        fake.text = "second run";
        jobs.Poll();

        const ControlJob* first = jobs.Find(*old);
        ASSERT_NE(first, nullptr);
        EXPECT_EQ(first->GetState(), ControlJobState::Succeeded);
        EXPECT_EQ(first->GetReading().text, "first run");
        ASSERT_EQ(first->GetLines().size(), 2u);
        EXPECT_EQ(first->GetLines()[1].text, "linked");
        EXPECT_EQ(first->GetLines()[1].kind, "step");
        EXPECT_EQ(jobs.Find(*next)->GetReading().text, "second run");
        EXPECT_TRUE(jobs.Find(*next)->GetLines().empty());
    }

    TEST_F(ControlJobsTest, AnOperationReplacedBeforeItsEndWasSeenEndsFailed) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        fake.End(ControlJobState::Succeeded);
        fake.Start();  // the panel started a new run within the same frame
        jobs.Poll();

        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Failed);
        EXPECT_EQ(jobs.Find(*id)->GetReading().error, "replaced by another run");
    }

    TEST_F(ControlJobsTest, ACancelOfAReplacedJobLeavesTheRunThatReplacedItAlone) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        fake.End(ControlJobState::Succeeded);
        fake.Start();  // the person's next run, before the registry read the kind again

        EXPECT_EQ(jobs.Cancel(*id), ControlJobState::Failed);
        EXPECT_EQ(fake.cancels, 0);
        EXPECT_TRUE(fake.running);
    }

    TEST_F(ControlJobsTest, TheOldestFinishedJobIsDroppedPastTheLimit) {
        Vector<String> ids;
        for (size_t i = 0; i < kMaxFinishedJobs + 2; ++i) {
            ids.push_back(*StartAndAdopt(fake, "fake"));
            fake.End(ControlJobState::Succeeded);
            jobs.Poll();
        }

        EXPECT_EQ(jobs.Find(ids[0]), nullptr);
        EXPECT_EQ(jobs.Find(ids[1]), nullptr);
        EXPECT_NE(jobs.Find(ids[2]), nullptr);
        EXPECT_EQ(jobs.List().size(), kMaxFinishedJobs);
    }

    TEST_F(ControlJobsTest, ARunningJobIsNeverDropped) {
        const Optional<String> running = StartAndAdopt(fake, "fake");
        FakeKind other;
        const ControlJobKindHandle otherHandle = jobs.RegisterKind("other", other);
        for (size_t i = 0; i < kMaxFinishedJobs + 3; ++i) {
            StartAndAdopt(other, "other");
            other.End(ControlJobState::Succeeded);
            jobs.Poll();
        }

        EXPECT_EQ(jobs.Find(*running)->GetState(), ControlJobState::Running);
        EXPECT_EQ(jobs.List().size(), kMaxFinishedJobs + 1);
    }

    TEST_F(ControlJobsTest, ListHasTheRunningJobsFirstAndThenTheFinishedNewestFirst) {
        const Optional<String> a = StartAndAdopt(fake, "fake");
        fake.End(ControlJobState::Succeeded);
        jobs.Poll();
        const Optional<String> b = StartAndAdopt(fake, "fake");
        fake.End(ControlJobState::Failed);
        jobs.Poll();
        FakeKind other;
        const ControlJobKindHandle otherHandle = jobs.RegisterKind("other", other);
        const Optional<String> c = StartAndAdopt(other, "other");

        const Vector<const ControlJob*> listed = jobs.List();
        ASSERT_EQ(listed.size(), 3u);
        EXPECT_EQ(listed[0]->GetId(), *c);
        EXPECT_EQ(listed[1]->GetId(), *b);
        EXPECT_EQ(listed[2]->GetId(), *a);
    }

    TEST_F(ControlJobsTest, AKindThatGoesAwayCancelsItsRunningJob) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        fake.text = "half way";
        jobs.Poll();

        handle.Reset();

        const ControlJob* job = jobs.Find(*id);
        ASSERT_NE(job, nullptr);
        EXPECT_EQ(job->GetState(), ControlJobState::Cancelled);
        EXPECT_EQ(job->GetReading().text, "half way");
        EXPECT_FALSE(jobs.GetOperation("fake").has_value());
    }

    TEST_F(ControlJobsTest, ARegistrationOfTheSameNameReplacesTheKindAndCancelsItsJob) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        FakeKind replacement;
        const ControlJobKindHandle replacementHandle = jobs.RegisterKind("fake", replacement);

        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Cancelled);
        handle.Reset();  // the old handle must not take the new kind away
        EXPECT_TRUE(jobs.GetOperation("fake").has_value());
    }

    TEST_F(ControlJobsTest, AHandleThatOutlivesTheRegistryIsHarmless) {
        ControlJobKindHandle late;
        {
            ControlJobs scoped;
            late = scoped.RegisterKind("scoped", fake);
        }
        late.Reset();
        // The late token is also that of "fake" in the live registry; a use after free shows only under the asan presets
        EXPECT_TRUE(jobs.GetOperation("fake").has_value());
    }

    TEST_F(ControlJobsTest, CancelReachesTheKindOnceAndLeavesAnEndedJobAlone) {
        const Optional<String> id = StartAndAdopt(fake, "fake");

        EXPECT_EQ(jobs.Cancel(*id), ControlJobState::Running);  // the kind needs frames to end
        EXPECT_EQ(jobs.Cancel(*id), ControlJobState::Running);
        EXPECT_EQ(fake.cancels, 1);

        fake.End(ControlJobState::Cancelled);
        EXPECT_EQ(jobs.Cancel(*id), ControlJobState::Cancelled);  // read at once
        EXPECT_EQ(jobs.Cancel(*id), ControlJobState::Cancelled);
        EXPECT_EQ(fake.cancels, 1);
        EXPECT_FALSE(jobs.Cancel("fake-99").has_value());
    }

    TEST_F(ControlJobsTest, CancelAnswersTheStateOfItsOwnJobWhenItEndsItAndAnOldFinishedOneIsDropped) {
        for (size_t i = 0; i < kMaxFinishedJobs; ++i) {
            StartAndAdopt(fake, "fake");
            fake.End(ControlJobState::Succeeded);
            jobs.Poll();
        }
        FakeKind other;
        const ControlJobKindHandle otherHandle = jobs.RegisterKind("other", other);
        fake.endsInCancel = true;
        other.endsInCancel = true;
        const Optional<String> older = StartAndAdopt(fake, "fake");
        const Optional<String> younger = StartAndAdopt(other, "other");

        ASSERT_EQ(jobs.Cancel(*older), ControlJobState::Cancelled);
        EXPECT_EQ(jobs.Cancel(*younger), ControlJobState::Cancelled);  // the last job of the registry: no job follows it
    }

    TEST_F(ControlJobsTest, LinesAreKeptAsTheLastOnesAndCountedFromTheFirstEver) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        for (size_t i = 0; i < kMaxJobKeptLines + 50; ++i) {
            fake.Print(Format("line {}", i));
        }
        jobs.Poll();

        const ControlJob* job = jobs.Find(*id);
        EXPECT_EQ(job->GetNextLine(), kMaxJobKeptLines + 50);
        EXPECT_EQ(job->GetFirstLine(), 50u);
        ASSERT_EQ(job->GetLines().size(), kMaxJobKeptLines);
        EXPECT_EQ(job->GetLines().front().text, "line 50");
        EXPECT_EQ(job->GetLines().back().text, Format("line {}", kMaxJobKeptLines + 49));
    }

    TEST_F(ControlJobsTest, LinesTheKindDroppedBeforeTheyWereReadLeaveAGapThatIsCounted) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        fake.Print("zero");
        jobs.Poll();

        fake.Print("one");
        fake.Print("two");
        fake.lines.erase(fake.lines.begin(), fake.lines.begin() + 2);  // the kind kept only "two" of them
        fake.dropped = 2;
        jobs.Poll();

        const ControlJob* job = jobs.Find(*id);
        ASSERT_EQ(job->GetLines().size(), 1u);
        EXPECT_EQ(job->GetFirstLine(), 2u);
        EXPECT_EQ(job->GetLines()[0].text, "two");
        EXPECT_EQ(job->GetNextLine(), 3u);
    }

    TEST_F(ControlJobsTest, ALongLineIsCutBetweenTwoUtf8Characters) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        String text(kMaxJobLineBytes - 1, 'a');
        text += "\xC3\xA9";  // the two bytes of one character straddle the limit
        fake.Print(text);
        fake.text = text;
        jobs.Poll();

        const ControlJob* job = jobs.Find(*id);
        ASSERT_EQ(job->GetLines().size(), 1u);
        EXPECT_EQ(job->GetLines()[0].text.size(), kMaxJobLineBytes - 1);
        EXPECT_EQ(job->GetReading().text.size(), kMaxJobLineBytes - 1);
    }

    TEST_F(ControlJobsTest, TheEndOfAFrameReadsTheRunningJobs) {
        const Optional<String> id = StartAndAdopt(fake, "fake");
        fake.End(ControlJobState::Succeeded);

        service.EndFrame();

        EXPECT_EQ(jobs.Find(*id)->GetState(), ControlJobState::Succeeded);
    }

    TEST_F(ControlJobsTest, TheLogNamesTheClientThatStartedTheJobAndHowItEnded) {
        const LogRecorder log;
        const IntrusivePtr<ControlClient> client = service.OpenLocalClient("claude");

        const Optional<String> id = StartAndAdopt(fake, "fake", client);
        fake.End(ControlJobState::Failed);
        jobs.Poll();
        LogEvent::Flush();

        EXPECT_NE(log.Find(LogLevel::Info, {"Job fake-1 started by claude"}), nullptr);
        EXPECT_NE(log.Find(LogLevel::Info, {"Job fake-1 ended: Failed"}), nullptr);
        EXPECT_EQ(jobs.Find(*id)->GetClient(), client.Get());
    }

}  // namespace BECore::Tests
