#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Scenario/ScenarioFile.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        /// The calls of one input that are judged: every one of them over the same answers would cost steps times the answer
        constexpr size_t kJudgedSteps = 32;

        /// A failure names a few values and lines, each cut
        constexpr size_t kMaxFailureText = 8 * kScenarioTextLimit;

        bool IsSameStep(const ScenarioStep& a, const ScenarioStep& b) {
            return a.method == b.method && a.params == b.params && a.expect == b.expect && a.note == b.note && a.within == b.within;
        }

        void CheckJudgement(JsonView expect, const ScenarioOutcome& outcome) {
            if (const Optional<ScenarioFailure> failure = JudgeScenarioExpect(expect, outcome)) {
                FUZZ_CHECK(!failure->expectation.empty());
                FUZZ_CHECK(failure->expected.size() <= kMaxFailureText && failure->actual.size() <= kMaxFailureText);
            }
        }

        /// The expectations of the file over answers made of the file's own text: its `expect` and its `params` are documents with what `find` and the pointers ask for
        void JudgeSteps(const Scenario& scenario) {
            const Vector<String> pushes{"{\"data\":{\"version\":1},\"event\":\"state_changed\"}", "not json"};
            const Vector<String> lines{"[Error] fuzz"};
            const ControlError error{"illegal_action", "refused"};
            JsonTape expect;
            JsonTape params;
            for (size_t i = 0; i < scenario.steps.size() && i < kJudgedSteps; ++i) {
                const ScenarioStep& step = scenario.steps[i];
                if (step.expect.empty()) {
                    continue;
                }
                FUZZ_CHECK(expect.Parse(step.expect).has_value());
                FUZZ_CHECK(CheckScenarioExpect(JsonView(expect, 0)).has_value());

                ScenarioOutcome outcome;
                outcome.events = pushes;
                outcome.logProblems = lines;
                outcome.logErrors = lines;
                outcome.result = JsonView(expect, 0);
                ScenarioVersionTracker tracker;
                outcome.versionStep = tracker.StepOf(outcome.result);
                CheckJudgement(JsonView(expect, 0), outcome);
                if (!step.params.empty() && params.Parse(step.params)) {
                    outcome.result = JsonView(params, 0);
                    outcome.versionStep = tracker.StepOf(outcome.result);
                    CheckJudgement(JsonView(expect, 0), outcome);
                }
                outcome.result = {};
                outcome.error = &error;
                CheckJudgement(JsonView(expect, 0), outcome);
            }
        }

    }  // namespace

    void FuzzScenarioFile(const uint8_t* data, size_t size) {
        const StringView text(reinterpret_cast<const char*>(data), size);
        const auto scenario = ParseScenario(text);
        if (!scenario) {
            FUZZ_CHECK(!scenario.error().message.empty());
            FUZZ_CHECK(scenario.error().line <= size);
            return;
        }
        FUZZ_CHECK(!scenario->header.app.empty());
        FUZZ_CHECK(scenario->steps.size() <= ScenarioLimits::kMaxSteps);

        // What is written reads back as the same calls, and writing it again changes nothing
        const String written = WriteScenario(*scenario);
        const auto again = ParseScenario(written);
        FUZZ_CHECK(again.has_value());
        FUZZ_CHECK(again->steps.size() == scenario->steps.size());
        for (size_t i = 0; i < scenario->steps.size(); ++i) {
            FUZZ_CHECK(IsSameStep(scenario->steps[i], again->steps[i]));
        }
        FUZZ_CHECK(WriteScenario(*again) == written);

        JudgeSteps(*scenario);
    }

}  // namespace BECore::Fuzz
