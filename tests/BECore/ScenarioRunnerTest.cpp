#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlLog.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Scenario/ScenarioHost.h>
#include <BECore/Scenario/ScenarioRunner.h>
#include <Common/ControlTestSupport.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class FakeScenarioHost final : public IScenarioHost {
        public:
            bool IsEditorRunMode() const override {
                return editor;
            }
            bool IsPlayRunning() const override {
                return playing;
            }
            void ClearTestValues() override {
                ++cleared;
            }
            String GetOpenScene() const override {
                return scene;
            }
            bool OpenScene(StringView name) override {
                if (name != "Person" && name != "Level") {
                    return false;
                }
                scene.assign(name.begin(), name.end());
                return true;
            }

            double GetFrameSeconds() const override {
                return 0.0;
            }
            Optional<double> GetLastGameFrameMs() const override {
                return frameMs;
            }
            String GetPictureFolder() const override {
                return {};
            }

            Optional<double> frameMs;
            bool editor = true;
            bool playing = false;
            int cleared = 0;
            String scene = "Person";
        };

        constexpr int kMaxCycles = 100000;

        /**
         * A service whose methods stand for an app: `perform_action` counts, its `state_changed` comes with the next frame, `get_state` answers the
         * count and the frames that ended. The parameter is the clock: the manual one ends a frame only for a deferred call.
         */
        class ScenarioRunnerTest : public ::testing::TestWithParam<bool> {
        protected:
            void SetUp() override {
                service.SetManualClock(GetParam());
                service.Log().Start();
                Register("play", [this](ControlCall& call) {
                    host.playing = true;
                    sceneAtPlay = host.scene;
                    call.ReplyEmpty();
                });
                Register("stop", [this](ControlCall& call) {
                    host.playing = false;
                    call.ReplyEmpty();
                });
                Register("step", [](ControlCall& call) {
                    const uint32_t frames = static_cast<uint32_t>(GetParamInt(call.Params(), "frames").value_or(1));
                    call.DeferFrames(frames, [](ControlCall& done) { done.ReplyEmpty(); });
                });
                Register("list_apps", [](ControlCall& call) {
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Member("active", "Fake");
                        writer.EndObject();
                    });
                });
                Register("state_load", [this](ControlCall& call) {
                    loaded = GetParamString(call.Params(), "path").value_or(String());
                    call.ReplyEmpty();
                });
                Register("perform_action", [this](ControlCall& call) {
                    if (GetParamString(call.Params(), "type") == String("bad")) {
                        call.Fail("illegal_action", "no such action");
                        return;
                    }
                    ++count;
                    changed = true;
                    Reply(call, count);
                });
                Register(
                    "get_state",
                    [this](ControlCall& call) {
                        call.Reply([this](JsonWriter& writer) {
                            writer.BeginObject();
                            writer.Member("count", count);
                            writer.Member("frames", frames);
                            writer.Member("version", count);
                            writer.EndObject();
                        });
                    },
                    /*quiet=*/true);
                Register("ui_back", [](ControlCall& call) {
                    LOG_ERROR("[ScenarioRunnerTest] the fake app broke");
                    call.ReplyEmpty();
                });
                Register("ui_type", [](ControlCall& call) {
                    call.Reply([](JsonWriter& writer) {
                        writer.BeginObject();
                        writer.Key("scriptErrors");
                        writer.BeginArray();
                        writer.Value("main.luau:3: nil value");
                        writer.EndArray();
                        writer.EndObject();
                    });
                });
                service.SetFrameEndHook("fake app", [this] {
                    ++frames;
                    if (std::exchange(changed, false)) {
                        service.Publish("state_changed", [this](JsonWriter& writer) {
                            writer.BeginObject();
                            writer.Member("app", "Fake");
                            writer.Member("version", count);
                            writer.EndObject();
                        });
                    }
                });
                runner = MakeUnique<ScenarioRunner>(service, host);
            }

            template <typename THandler>
            void Register(StringView method, THandler handler, bool quiet = false) {
                const String name(method.begin(), method.end());
                service.RegisterHandler(method, [this, name, handler = std::move(handler)](ControlCall& call) mutable {
                    calls.push_back(name);
                    handler(call);
                });
                service.DescribeMethod(method, {.summary = "fake", .quiet = quiet});
            }

            static void Reply(ControlCall& call, int64_t version) {
                call.Reply([version](JsonWriter& writer) {
                    writer.BeginObject();
                    writer.Member("version", version);
                    writer.EndObject();
                });
            }

            static ScenarioRunEntry Entry(StringView name, StringView lines, StringView header = R"({"scenario":1,"app":"Fake"})") {
                const String text = "{}\n{}"_format(header, lines);
                auto scenario = ParseScenario(text);
                EXPECT_TRUE(scenario.has_value()) << (scenario ? "" : scenario.error().message.c_str());
                ScenarioRunEntry entry;
                entry.name.assign(name.begin(), name.end());
                entry.folder = "/project/scenarios";
                if (scenario) {
                    entry.scenario = std::move(*scenario);
                }
                return entry;
            }

            void Start(Vector<ScenarioRunEntry> entries) {
                const auto started = runner->Start(std::move(entries));
                ASSERT_TRUE(started.has_value()) << started.error().message.c_str();
            }

            /// One iteration of the application's loop: a game frame, or on the manual clock with nothing due an idle cycle
            void Cycle() {
                if (runner) {
                    runner->BeforeDrain();
                }
                service.Drain();
                if (runner) {
                    runner->AfterDrain();
                }
                if (!GetParam() || service.IsStepDue()) {
                    service.EndFrame();
                }
            }

            const ScenarioReport& Run(Vector<ScenarioRunEntry> entries) {
                Start(std::move(entries));
                for (int i = 0; i < kMaxCycles && runner->IsRunning(); ++i) {
                    Cycle();
                }
                EXPECT_FALSE(runner->IsRunning());
                return runner->GetReport();
            }

            /// Cycles until @p method has been called @p times times
            void CycleUntil(StringView method, int times = 1) {
                for (int i = 0; i < kMaxCycles && Count(method) < times; ++i) {
                    Cycle();
                }
                ASSERT_EQ(Count(method), times);
            }

            int Count(StringView method) const {
                int count = 0;
                for (const String& call : calls) {
                    count += StringView(call) == method ? 1 : 0;
                }
                return count;
            }

            String Calls() const {
                String text;
                for (const String& call : calls) {
                    text += call;
                    text += ' ';
                }
                return text;
            }

            ControlService service;
            FakeScenarioHost host;
            UniquePtr<ScenarioRunner> runner;
            Vector<String> calls;
            String loaded;
            String sceneAtPlay;
            int64_t count = 0;
            int64_t frames = 0;
            bool changed = false;
        };

        INSTANTIATE_TEST_SUITE_P(ScenarioRunnerClocks, ScenarioRunnerTest, ::testing::Bool(), [](const ::testing::TestParamInfo<bool>& info) { return info.param ? "Manual" : "Real"; });

    }  // namespace

    TEST_P(ScenarioRunnerTest, APassedRunPlaysFromTheHeaderAndPutsThingsBack) {
        const ScenarioReport& report = Run({Entry("walk",
                                                  R"({"method":"perform_action","params":{"type":"go"},"expect":{"event":{"name":"state_changed","equal":{"version":1}}}}
{"method":"perform_action","params":{"type":"go"},"expect":{"versionStep":1}}
{"method":"perform_action","params":{"type":"bad"},"expect":{"error":"illegal_action"}}
{"method":"state_load","params":{"path":"later.state.xml"}}
{"method":"get_state","expect":{"equal":{"count":2},"logClean":true}})",
                                                  R"({"scenario":1,"app":"Fake","scene":"Level","state":"states/start.state.xml"})")});

        ASSERT_EQ(report.scenarios.size(), 1u);
        const ScenarioResult& result = report.scenarios[0];
        EXPECT_TRUE(result.passed) << (result.failure ? result.failure->actual.c_str() : "");
        EXPECT_FALSE(report.cancelled);
        EXPECT_GT(result.frames, 0u);
        EXPECT_EQ(Count("play"), 1);
        EXPECT_EQ(Count("stop"), 1);
        EXPECT_TRUE(StringView(Calls()).starts_with("play step state_load list_apps perform_action ")) << Calls().c_str();
        EXPECT_EQ(loaded, "/project/scenarios/later.state.xml");
        EXPECT_EQ(sceneAtPlay, "Level");
        EXPECT_EQ(host.scene, "Person");
        EXPECT_EQ(host.cleared, 1);
        EXPECT_FALSE(host.playing);
        EXPECT_EQ(service.GetPublishObserverCount(), 0u);
    }

    TEST_P(ScenarioRunnerTest, AFailedLineIsReportedAndTheNextScenarioRuns) {
        const ScenarioReport& report = Run({Entry("broken", "{\"method\":\"perform_action\",\"params\":{\"type\":\"go\"}}\n"
                                                            "{\"method\":\"get_state\",\"expect\":{\"equal\":{\"count\":5}}}\n"
                                                            "{\"method\":\"ui_back\"}"),
                                            Entry("fine", R"({"method":"get_state","expect":{"equal":{"count":1}}})")});

        ASSERT_EQ(report.scenarios.size(), 2u);
        ASSERT_TRUE(report.scenarios[0].failure);
        const ScenarioLineReport& failure = *report.scenarios[0].failure;
        EXPECT_FALSE(report.scenarios[0].passed);
        EXPECT_EQ(failure.line, 3u);
        EXPECT_EQ(failure.method, "get_state");
        EXPECT_EQ(failure.expectation, "equal");
        EXPECT_EQ(failure.expected, "count = 5");
        EXPECT_EQ(failure.actual, "count = 1");
        EXPECT_EQ(Count("ui_back"), 0);
        EXPECT_TRUE(report.scenarios[1].passed);
        EXPECT_EQ(Count("stop"), 2);
        EXPECT_EQ(host.cleared, 2);
    }

    TEST_P(ScenarioRunnerTest, AWalkToLineIsReadAndWaitsForItsFrames) {
        Register("walk_to", [this](ControlCall& call) {
            call.DeferFrames(30, [this](ControlCall& done) {
                done.Reply([this](JsonWriter& writer) {
                    writer.BeginObject();
                    writer.Member("arrived", frames >= 30);
                    writer.EndObject();
                });
            });
        });

        const ScenarioReport& report = Run({Entry("walk", R"({"method":"walk_to","params":{"node":"Hero","target":"Shop"},"expect":{"equal":{"arrived":true}}})")});

        ASSERT_EQ(report.scenarios.size(), 1u);
        EXPECT_FALSE(report.scenarios.front().failure.has_value()) << report.scenarios.front().failure->actual.c_str();
        EXPECT_EQ(Count("walk_to"), 1);
    }

    TEST_P(ScenarioRunnerTest, WithinTriesALineAgainUntilItHoldsOrTheGameTimeIsUp) {
        const ScenarioReport& report =
            Run({Entry("late", R"({"method":"get_state","expect":{"atLeast":{"/frames":8}},"within":1})"), Entry("never", R"({"method":"get_state","expect":{"equal":{"count":1}},"within":0.1})")});

        ASSERT_EQ(report.scenarios.size(), 2u);
        EXPECT_TRUE(report.scenarios[0].passed);
        ASSERT_TRUE(report.scenarios[1].failure);
        EXPECT_EQ(report.scenarios[1].failure->actual, "count = 0");
        // A tenth of a second of game time is six frames: after the frame that starts the app, one before each of six more tries
        calls.clear();
        (void)Run({Entry("never", R"({"method":"get_state","expect":{"equal":{"count":1}},"within":0.1})")});
        EXPECT_EQ(Count("step"), 1 + 6);
        EXPECT_EQ(Count("get_state"), 1 + 6);
    }

    TEST_P(ScenarioRunnerTest, WithinIsOnlyForACallThatReads) {
        const ScenarioReport& report = Run({Entry("acts", R"({"method":"perform_action","params":{"type":"go"},"within":1})")});

        ASSERT_TRUE(report.scenarios[0].failure);
        EXPECT_EQ(report.scenarios[0].failure->expectation, "within");
        EXPECT_EQ(Count("perform_action"), 0);
        EXPECT_EQ(Count("stop"), 1);
    }

    TEST_P(ScenarioRunnerTest, AnEventThatNeverComesFailsAfterItsGameFrames) {
        const ScenarioReport& report = Run({Entry("quiet", R"({"method":"get_state","expect":{"event":{"name":"state_changed","timeout":0.05}}})")});

        ASSERT_TRUE(report.scenarios[0].failure);
        EXPECT_EQ(report.scenarios[0].failure->expectation, "event");
        // Three frames of waiting after the one that starts the app
        EXPECT_EQ(Count("step"), 1 + 3);
        EXPECT_EQ(service.GetPublishObserverCount(), 0u);
    }

    TEST_P(ScenarioRunnerTest, ErrorsInTheLogAndInTheScriptsFailTheirLines) {
        const ScenarioReport& report = Run({Entry("logs", "{\"method\":\"get_state\",\"expect\":{\"logNoErrors\":true}}\n{\"method\":\"ui_back\"}"), Entry("script", R"({"method":"ui_type"})"),
                                            Entry("expected", R"({"method":"ui_type","expect":{"error":"none"}})")});

        ASSERT_TRUE(report.scenarios[0].failure);
        EXPECT_EQ(report.scenarios[0].failure->expectation, "logNoErrors");
        EXPECT_EQ(report.scenarios[0].failure->line, 2u);
        ASSERT_EQ(report.scenarios[0].logErrors.size(), 1u);
        EXPECT_NE(report.scenarios[0].logErrors[0].find("the fake app broke"), String::npos);
        ASSERT_TRUE(report.scenarios[1].failure);
        EXPECT_EQ(report.scenarios[1].failure->expectation, "scriptErrors");
        EXPECT_EQ(report.scenarios[1].failure->actual, "main.luau:3: nil value");
        // A line that expects an error is judged by that alone
        ASSERT_TRUE(report.scenarios[2].failure);
        EXPECT_EQ(report.scenarios[2].failure->expectation, "error");
    }

    TEST_P(ScenarioRunnerTest, AHeaderThatDoesNotFitFailsBeforeTheFirstLine) {
        ScenarioRunEntry unreadable = Entry("unreadable", "");
        unreadable.refusal = "walk.jsonl:2: not JSON";
        const ScenarioReport& report = Run({Entry("app", R"({"method":"get_state"})", R"({"scenario":1,"app":"Other"})"),
                                            Entry("scene", R"({"method":"get_state"})", R"({"scenario":1,"app":"Fake","scene":"Cellar"})"), std::move(unreadable)});

        ASSERT_EQ(report.scenarios.size(), 3u);
        EXPECT_EQ(report.scenarios[0].failure->expectation, "app");
        EXPECT_EQ(report.scenarios[0].failure->actual, "Fake");
        EXPECT_EQ(report.scenarios[1].failure->expectation, "scene");
        EXPECT_EQ(report.scenarios[2].failure->actual, "walk.jsonl:2: not JSON");
        EXPECT_EQ(Count("get_state"), 0);
        EXPECT_EQ(Count("play"), 1);
        EXPECT_EQ(host.scene, "Person");
        EXPECT_FALSE(host.playing);
    }

    TEST_P(ScenarioRunnerTest, ACancelEndsTheWaitStopsThePlayAndStartsNoOtherScenario) {
        Start({Entry("first", R"({"method":"get_state","expect":{"equal":{"count":1}},"within":300})", R"({"scenario":1,"app":"Fake","scene":"Level"})"), Entry("second", "")});
        CycleUntil("get_state", 3);
        runner->Cancel();
        for (int i = 0; i < kMaxCycles && runner->IsRunning(); ++i) {
            Cycle();
        }

        const ScenarioReport& report = runner->GetReport();
        EXPECT_TRUE(report.cancelled);
        ASSERT_EQ(report.scenarios.size(), 1u);
        ASSERT_TRUE(report.scenarios[0].failure);
        EXPECT_EQ(report.scenarios[0].failure->expectation, "cancelled");
        EXPECT_LE(Count("get_state"), 4);
        EXPECT_EQ(Count("stop"), 1);
        EXPECT_EQ(host.cleared, 1);
        EXPECT_EQ(host.scene, "Person");
    }

    TEST_P(ScenarioRunnerTest, ThePersonsStopEndsTheRun) {
        Start({Entry("first", R"({"method":"get_state","expect":{"equal":{"count":1}},"within":300})"), Entry("second", "")});
        CycleUntil("get_state", 2);
        host.playing = false;
        for (int i = 0; i < kMaxCycles && runner->IsRunning(); ++i) {
            Cycle();
        }

        const ScenarioReport& report = runner->GetReport();
        EXPECT_TRUE(report.cancelled);
        ASSERT_EQ(report.scenarios.size(), 1u);
        EXPECT_EQ(report.scenarios[0].failure->actual, "it was stopped");
    }

    TEST_P(ScenarioRunnerTest, ALongFrameOfTheLinesFailsAScenarioWithALimit) {
        host.frameMs = 40.0;
        const StringView line = R"({"method":"step"})";
        const ScenarioReport& report = Run({Entry("slow", line, R"({"scenario":1,"app":"Fake","maxFrameMs":20})"), Entry("allowed", line, R"({"scenario":1,"app":"Fake","maxFrameMs":50})")});

        ASSERT_EQ(report.scenarios.size(), 2u);
        ASSERT_TRUE(report.scenarios[0].failure);
        EXPECT_EQ(report.scenarios[0].failure->expectation, "maxFrameMs");
        EXPECT_EQ(report.scenarios[0].failure->actual, "40 ms at line 2");
        EXPECT_TRUE(report.scenarios[1].passed);
        EXPECT_EQ(report.scenarios[1].worstFrameMs, 40.0);
    }

    TEST_P(ScenarioRunnerTest, ARunIsRefusedOutsideTheEditorDuringAPlayAndDuringARun) {
        const auto code = [this] {
            const auto started = runner->Start({Entry("a", "")});
            return started ? String() : started.error().code;
        };
        host.editor = false;
        EXPECT_EQ(code(), "not_editor");
        host.editor = true;
        host.playing = true;
        EXPECT_EQ(code(), "playing");
        host.playing = false;
        EXPECT_EQ(code(), "");
        EXPECT_EQ(code(), "busy");
    }

    TEST_P(ScenarioRunnerTest, AReplyAfterTheRunnerIsGoneTouchesNothing) {
        Start({Entry("a", R"({"method":"get_state"})")});
        CycleUntil("step");
        runner.reset();
        for (int i = 0; i < 3; ++i) {
            Cycle();
        }
        EXPECT_EQ(Count("get_state"), 0);
    }

    TEST(ScenarioRunnerAllowlistTest, AFileCannotNameACallThatWritesOrLeaves) {
        for (const StringView line : {StringView(R"({"method":"quit"})"), StringView(R"({"method":"stop"})"), StringView(R"({"method":"scenario_run"})"),
                                      StringView(R"({"method":"editor_command","params":{"id":"export.run"}})"), StringView(R"({"method":"imgui_input"})"),
                                      StringView(R"({"method":"state_dump","params":{"path":"a.state.xml"}})"), StringView(R"({"method":"batch"})"),
                                      StringView(R"({"method":"state_load","params":{"path":"../a.state.xml"}})"), StringView(R"({"method":"state_load","params":{"path":"/tmp/a.state.xml"}})")}) {
            const String text = "{{\"scenario\":1,\"app\":\"a\"}}\n{}"_format(line);
            const auto scenario = ParseScenario(text);
            ASSERT_FALSE(scenario.has_value()) << String(line.begin(), line.end()).c_str();
            EXPECT_EQ(scenario.error().line, 2u);
        }
        EXPECT_TRUE(ParseScenario("{\"scenario\":1,\"app\":\"a\"}\n{\"method\":\"state_load\",\"params\":{\"path\":\"s/a.state.xml\"}}").has_value());
    }

}  // namespace BECore::Tests
