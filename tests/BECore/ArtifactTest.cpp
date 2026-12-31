#include <BECore/FakeBagiCiRunner.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Common/Wait.h>
#include <SDL3/SDL_platform_defines.h>
#include <Widgets/Artifacts/ArtifactGet.h>
#include <Widgets/Artifacts/ArtifactList.h>
#include <Widgets/Artifacts/ArtifactPut.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kRow = R"("id":7,"project":"lab","kind":"run","sha256":"a","note":"","machine":"mac","madeAt":"t","size":1)";

        String SentReport() {
            return Format(R"({{"ok":true,"builds":[{{"path":"p","status":"sent",{}}}],"page":null}})", kRow);
        }

        BagiCiAnswer Stopped() {
            return {-15, {}, {}};
        }

        /// A new runner, kept in @p kept for the test to drive
        UniquePtr<IBagiCiRunner> Fake(FakeBagiCiRunner*& kept) {
            auto runner = MakeUnique<FakeBagiCiRunner>();
            kept = runner.get();
            return runner;
        }

        /// The jobs of a kind the engine does not name
        class ArtifactTest : public ::testing::Test {
        protected:
            BagiCiPutRequest PutRequest() const {
                return {.kind = "run"_intern, .paths = {String(_run.View())}};
            }

            ArtifactGetRequest GetRequest() const {
                return {.kind = "run"_intern, .project = "lab", .into = _into, .build = 3};
            }

            TestTempFolder _root{"Artifact"};
            Path _run = _root.Root() / "run 1";
            Path _into = _root.Root() / "got";
            Optional<String> _program = String("bagi-ci");
            /// Each job's own, which the job owns
            FakeBagiCiRunner* _listRunner = nullptr;
            FakeBagiCiRunner* _putRunner = nullptr;
            FakeBagiCiRunner* _getRunner = nullptr;
            ArtifactList _list{Fake(_listRunner)};
            ArtifactPut _put{Fake(_putRunner)};
            ArtifactGet _get{Fake(_getRunner)};
        };

        TEST_F(ArtifactTest, AListAsksForItsKindAndAnswersOnce) {
            ASSERT_TRUE(_list.Start(_program, {.kind = "run"_intern, .project = "lab"}).has_value());
            EXPECT_EQ(_listRunner->started.back(), (Vector<String>{"bagi-ci", "builds", "--kind", "run", "--project=lab", "--json"}));
            EXPECT_FALSE(_list.Poll());

            _listRunner->answer = BagiCiAnswer{0, Format(R"({{"ok":true,"builds":[{{{}}}]}})", kRow), {}};
            const auto listed = _list.Poll();

            ASSERT_TRUE(listed.has_value());
            ASSERT_TRUE(listed->has_value()) << listed->error().c_str();
            ASSERT_EQ((*listed)->builds.size(), 1u);
            EXPECT_EQ((*listed)->builds.front().kind, "run");
            EXPECT_FALSE(_list.Poll());
            EXPECT_FALSE(_list.IsRunning());
        }

        TEST_F(ArtifactTest, APutSendsItsPathWithTheNoteAsOneLineAndTellsItsProgress) {
            BagiCiPutRequest request = PutRequest();
            request.name = "lab";
            request.note = String("first\ntry ");
            ASSERT_TRUE(_put.Start(_program, request).has_value());
            EXPECT_EQ(_putRunner->started.back(), (Vector<String>{"bagi-ci", "put", "--name=lab", Format("--run={}", _run.View()), "--note=first try"}));
            _putRunner->progress = {0.5f, false};
            EXPECT_FLOAT_EQ(_put.GetProgress().fraction, 0.5f);
            EXPECT_FALSE(_put.GetProgress().packing);

            _putRunner->answer = BagiCiAnswer{0, SentReport(), {}};
            const auto sent = _put.Poll();

            ASSERT_TRUE(sent.has_value());
            ASSERT_TRUE(sent->has_value()) << sent->error().c_str();
            EXPECT_EQ((*sent)->build.id, 7);
        }

        TEST_F(ArtifactTest, AGetSucceedsOnlyWithSomethingWhereItWasToGo) {
            const String report = Format(R"({{"ok":true,"path":"x","build":{{{}}}}})", kRow);
            ASSERT_TRUE(_get.Start(_program, GetRequest()).has_value());
            EXPECT_EQ(_getRunner->started.back(), (Vector<String>{"bagi-ci", "get", "--kind=run", Format("--into={}", _into.View()), "--build=3", "--", "lab"}));
            _getRunner->answer = BagiCiAnswer{0, report, {}};
            const auto nothing = _get.Poll();
            ASSERT_TRUE(nothing.has_value());
            EXPECT_FALSE(nothing->has_value());

            ASSERT_TRUE(_get.Start(_program, GetRequest()).has_value());
            WriteFile(_into, "a run that is one file");
            _getRunner->answer = BagiCiAnswer{0, report, {}};
            const auto got = _get.Poll();
            ASSERT_TRUE(got.has_value());
            ASSERT_TRUE(got->has_value()) << got->error().c_str();
            EXPECT_EQ((*got)->build.id, 7);
        }

        TEST_F(ArtifactTest, ACancelThatStoppedTheCommandSaysCancelledAndTheNextStartForgetsIt) {
            ASSERT_TRUE(_put.Start(_program, PutRequest()).has_value());
            ASSERT_TRUE(_get.Start(_program, GetRequest()).has_value());
            _put.Cancel();
            _get.Cancel();
            EXPECT_TRUE(_putRunner->cancelled);
            EXPECT_TRUE(_getRunner->cancelled);
            _putRunner->answer = Stopped();
            _getRunner->answer = Stopped();

            const auto sent = _put.Poll();
            const auto got = _get.Poll();

            ASSERT_TRUE(sent.has_value() && got.has_value());
            ASSERT_FALSE(sent->has_value());
            ASSERT_FALSE(got->has_value());
            EXPECT_EQ(sent->error(), ArtifactPut::kCancelled);
            EXPECT_EQ(got->error(), ArtifactGet::kCancelled);

            ASSERT_TRUE(_put.Start(_program, PutRequest()).has_value());
            EXPECT_FALSE(_put.IsCancelAsked());
        }

        TEST_F(ArtifactTest, ACancelThatCameTooLateLeavesTheSuccessAndSaysItWasAsked) {
            ASSERT_TRUE(_put.Start(_program, PutRequest()).has_value());
            ASSERT_TRUE(_get.Start(_program, GetRequest()).has_value());
            _put.Cancel();
            _get.Cancel();
            WriteFile(_into, "downloaded");
            _putRunner->answer = BagiCiAnswer{0, SentReport(), {}};
            _getRunner->answer = BagiCiAnswer{0, Format(R"({{"ok":true,"path":"x","build":{{{}}}}})", kRow), {}};

            const auto sent = _put.Poll();
            const auto got = _get.Poll();

            ASSERT_TRUE(sent.has_value() && got.has_value());
            EXPECT_TRUE(sent->has_value());
            EXPECT_TRUE(got->has_value());
            EXPECT_TRUE(_put.IsCancelAsked());
            EXPECT_TRUE(_get.IsCancelAsked());
        }

        TEST_F(ArtifactTest, StartRefusesWithASentenceAndRunsNothing) {
            const auto refused = [](const std::expected<void, String>& started, StringView reason) {
                ASSERT_FALSE(started.has_value()) << String(reason).c_str();
                EXPECT_NE(started.error().find(String(reason)), String::npos) << started.error().c_str();
            };
            refused(_list.Start(std::nullopt, {.kind = "run"_intern}), "has no bagi-ci");
            refused(_list.Start(_program, {.kind = "Run"_intern}), "no kind");
            BagiCiPutRequest two = PutRequest();
            two.paths.push_back(two.paths.front());
            refused(_put.Start(_program, two), "one path");
            BagiCiPutRequest relative = PutRequest();
            relative.paths = {String("run 1")};
            refused(_put.Start(_program, relative), "absolute");
            ArtifactGetRequest get = GetRequest();
            get.into = Path("got");
            refused(_get.Start(_program, get), "absolute");
            get = GetRequest();
            get.project.clear();
            refused(_get.Start(_program, get), "name of a project");
            EXPECT_TRUE(_listRunner->started.empty());
            EXPECT_TRUE(_putRunner->started.empty());
            EXPECT_TRUE(_getRunner->started.empty());

            ASSERT_TRUE(_put.Start(_program, PutRequest()).has_value());
            refused(_put.Start(_program, PutRequest()), "running");
            EXPECT_EQ(_putRunner->started.size(), 1u);
        }

        TEST_F(ArtifactTest, AnAnswerOfAWrongShapeIsRefused) {
            ASSERT_TRUE(_list.Start(_program, {.kind = "run"_intern}).has_value());
            ASSERT_TRUE(_put.Start(_program, PutRequest()).has_value());
            ASSERT_TRUE(_get.Start(_program, GetRequest()).has_value());
            WriteFile(_into, "downloaded");
            _listRunner->answer = BagiCiAnswer{0, R"({"ok":true,"builds":[1]})", {}};
            _putRunner->answer = BagiCiAnswer{0, R"({"ok":true,"builds":[{"path":"p","status":"maybe"}]})", {}};
            _getRunner->answer = BagiCiAnswer{0, R"({"ok":true,"path":"x"})", {}};

            const auto listed = _list.Poll();
            const auto sent = _put.Poll();
            const auto got = _get.Poll();

            ASSERT_TRUE(listed.has_value() && sent.has_value() && got.has_value());
            EXPECT_FALSE(listed->has_value());
            EXPECT_FALSE(sent->has_value());
            EXPECT_FALSE(got->has_value());
        }

#if !defined(SDL_PLATFORM_WINDOWS) && !defined(SDL_PLATFORM_EMSCRIPTEN)
        TEST_F(ArtifactTest, APutOfTheRealRunnerReadsTheProgressAndThenTheReport) {
            const Path seen = _root.Root() / "seen";
            // Ends only once the test has seen the progress; the bound ends it when the test never does
            const String program = _root.Write("bagi-ci", Format("#!/bin/sh\n"
                                                                 "echo '[1/1] run.zip 40%' >&2\n"
                                                                 "i=0\n"
                                                                 "while [ ! -e \"{}\" ] && [ $i -lt 3000 ]; do sleep 0.02; i=$((i+1)); done\n"
                                                                 "echo '{}'\n",
                                                                 seen.View(), SentReport()));
            MakeExecutable(Path(StringView(program)));
            ArtifactPut put;

            const auto started = put.Start(program, PutRequest());
            ASSERT_TRUE(started.has_value()) << started.error().c_str();
            Optional<std::expected<BagiCiSent, String>> sent;
            const bool progressed = WaitUntil([&] {
                sent = put.Poll();
                return sent.has_value() || put.GetProgress().fraction > 0.0f;
            });
            ASSERT_TRUE(progressed);
            EXPECT_FLOAT_EQ(put.GetProgress().fraction, 0.4f);
            EXPECT_FALSE(put.GetProgress().packing);
            WriteFile(seen, "");
            ASSERT_TRUE(WaitUntil([&] {
                sent = put.Poll();
                return sent.has_value();
            }));

            ASSERT_TRUE(sent->has_value()) << sent->error().c_str();
            EXPECT_EQ((*sent)->build.id, 7);
        }
#endif

    }  // namespace

}  // namespace BECore::Tests
