#include <BECore/Control/JsonViewOps.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Scenario/ScenarioExpect.h>
#include <BECore/Scenario/ScenarioFile.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        String TextOf(JsonView value) {
            String text;
            JsonWriter writer(text);
            WriteJson(writer, value);
            return text;
        }

        JsonView Member(JsonView object, StringView name) {
            return object.Find(name).value_or(JsonView{});
        }

        /// One case of the shared table, judged with what its members say the player saw
        Optional<ScenarioFailure> JudgeCase(JsonView entry) {
            ScenarioOutcome outcome;
            ControlError error;
            if (const JsonView failed = Member(entry, "error"); failed.IsValid()) {
                Member(failed, "code").ReadText(error.code);
                Member(failed, "message").ReadText(error.message);
                outcome.error = &error;
            } else {
                outcome.result = Member(entry, "answer");
            }
            ScenarioVersionTracker tracker;
            if (const Optional<int64_t> previous = Member(entry, "previousVersion").AsInt64()) {
                const String text = "{{\"version\":{}}}"_format(*previous);
                JsonTape tape;
                EXPECT_TRUE(tape.Parse(text).has_value());
                (void)tracker.StepOf(JsonView(tape, 0));
            }
            outcome.versionStep = tracker.StepOf(outcome.result);
            Vector<String> events;
            for (const JsonView event : Member(entry, "events").Items()) {
                events.push_back(TextOf(event));
            }
            Vector<String> problems;
            for (const JsonView line : Member(entry, "logProblems").Items()) {
                line.ReadText(problems.emplace_back());
            }
            outcome.events = events;
            outcome.logProblems = problems;
            ScenarioReferenceCheck reference;
            if (const Optional<bool> ok = Member(entry, "referenceOk").AsBool()) {
                reference = ScenarioReferenceCheck{*ok, "as the reference", "changed"};
                outcome.reference = &reference;
            }
            return JudgeScenarioExpect(Member(entry, "expect"), outcome);
        }

        /// The judgement of one `expect` over one answer, both as text
        Optional<ScenarioFailure> Judge(StringView expect, StringView answer) {
            JsonTape expectTape;
            JsonTape answerTape;
            EXPECT_TRUE(expectTape.Parse(expect).has_value());
            EXPECT_TRUE(answerTape.Parse(answer).has_value());
            const auto checked = CheckScenarioExpect(JsonView(expectTape, 0));
            EXPECT_TRUE(checked.has_value()) << (checked ? "" : checked.error().c_str());
            ScenarioOutcome outcome;
            outcome.result = JsonView(answerTape, 0);
            return JudgeScenarioExpect(JsonView(expectTape, 0), outcome);
        }

        constexpr StringView kTree = R"({"canvases":[{"name":"hud","elements":[
            {"name":"score","text":"10","visible":true},
            {"name":"coin","text":"a","visible":true},
            {"name":"coin","text":"b","visible":false,"inner":{"name":"coin","text":"c"}}]}],"health":75.5})";

    }  // namespace

    TEST(ScenarioExpectTest, TheSharedTableIsJudgedAsThePythonPlayerDoes) {
        const Path file = Path(__FILE__).Parent().Parent().Parent() / "tools" / "control" / "tests" / "data" / "scenario_expect_cases.json";
        const auto text = ReadTextFile(file);
        ASSERT_TRUE(text.has_value()) << text.error().c_str();
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(*text).has_value());
        const JsonView cases = Member(JsonView(tape, 0), "cases");
        ASSERT_GT(cases.Size(), 0u);
        for (const JsonView entry : cases.Items()) {
            String name;
            Member(entry, "name").ReadText(name);
            SCOPED_TRACE(name.c_str());
            ASSERT_TRUE(CheckScenarioExpect(Member(entry, "expect")).has_value());
            const Optional<ScenarioFailure> failure = JudgeCase(entry);
            String expected;
            Member(entry, "fails").ReadText(expected);
            EXPECT_EQ(failure ? failure->expectation : StringView(), StringView(expected));
        }
    }

    TEST(ScenarioExpectTest, FindLooksForObjectsAnywhereInTheAnswer) {
        EXPECT_FALSE(Judge(R"({"find":[{"where":{"name":"score"},"equal":{"text":"10","visible":true}}]})", kTree));
        EXPECT_FALSE(Judge(R"({"find":[{"where":{"name":"coin"},"count":3}]})", kTree));
        EXPECT_FALSE(Judge(R"({"find":[{"where":{"name":"gem"},"count":0}]})", kTree));
        EXPECT_FALSE(Judge(R"({"find":[{"where":{"name":"coin","visible":false},"equal":{"text":"b"}}]})", kTree));

        const Optional<ScenarioFailure> first = Judge(R"({"find":[{"where":{"name":"coin"},"equal":{"text":"b"}}]})", kTree);
        ASSERT_TRUE(first);
        EXPECT_EQ(first->expectation, "find");
        EXPECT_NE(first->expected.find("text = \"b\""), String::npos) << first->expected.c_str();
        EXPECT_EQ(first->actual, "text = \"a\"");

        const Optional<ScenarioFailure> count = Judge(R"({"find":[{"where":{"name":"coin"},"count":0}]})", kTree);
        ASSERT_TRUE(count);
        EXPECT_EQ(count->actual, "3 object(s) match");

        const Optional<ScenarioFailure> none = Judge(R"({"find":[{"where":{"name":"score"}},{"where":{"name":"gem"}}]})", kTree);
        ASSERT_TRUE(none);
        EXPECT_NE(none->expected.find("find[1]"), String::npos);
        EXPECT_EQ(none->actual, "no object matches");
    }

    TEST(ScenarioExpectTest, BoundsTakeANumberAtThePointer) {
        EXPECT_FALSE(Judge(R"({"atMost":{"/health":75.5},"atLeast":{"/health":75.5,"/canvases/0/elements/0/name":-1}})", R"({"health":75.5,"canvases":[{"elements":[{"name":0}]}]})"));
        const Optional<ScenarioFailure> over = Judge(R"({"atMost":{"/health":75}})", kTree);
        ASSERT_TRUE(over);
        EXPECT_EQ(over->expectation, "atMost");
        EXPECT_EQ(over->expected, "/health <= 75");
        EXPECT_EQ(over->actual, "/health = 75.5");
        const Optional<ScenarioFailure> missing = Judge(R"({"atLeast":{"/mana":0}})", kTree);
        ASSERT_TRUE(missing);
        EXPECT_EQ(missing->actual, "/mana = <absent>");
        EXPECT_TRUE(Judge(R"({"atLeast":{"/canvases/0/name":0}})", kTree));
    }

    TEST(ScenarioExpectTest, LogNoErrorsLetsAWarningPass) {
        JsonTape tape;
        ASSERT_TRUE(tape.Parse(R"({"logNoErrors":true})").has_value());
        const Vector<String> warnings{"[Warning] careful"};
        const Vector<String> errors{"[Error] broken"};
        ScenarioOutcome outcome;
        outcome.logProblems = warnings;
        EXPECT_FALSE(JudgeScenarioExpect(JsonView(tape, 0), outcome));
        outcome.logErrors = errors;
        const Optional<ScenarioFailure> failure = JudgeScenarioExpect(JsonView(tape, 0), outcome);
        ASSERT_TRUE(failure);
        EXPECT_EQ(failure->expectation, "logNoErrors");
        EXPECT_EQ(failure->actual, "1 line(s):\n    [Error] broken");
    }

    TEST(ScenarioExpectTest, ALongValueIsCutBetweenCharacters) {
        String answer = "{\"text\":\"";
        for (size_t i = 0; i < kScenarioTextLimit; ++i) {
            answer += "é";
        }
        answer += "\"}";
        const Optional<ScenarioFailure> failure = Judge(R"({"equal":{"text":""}})", answer);
        ASSERT_TRUE(failure);
        // "text = " and the quote, then whole two-byte characters only
        EXPECT_LE(failure->actual.size(), kScenarioTextLimit + StringView("text = ...").size());
        EXPECT_TRUE(StringView(failure->actual).ends_with("é..."));
    }

    TEST(ScenarioExpectFileTest, ALineKeepsItsNumberParamsAndEngineMembers) {
        constexpr StringView kText = "{\"scenario\":1,\"app\":\"Player\",\"scene\":\"Level\",\"state\":\"states/a.state.xml\",\"maxFrameMs\":33.5,\"title\":null}\n"
                                     "\n"
                                     "{\"method\": \"ui_click\", \"params\": {\"name\": \"start\"}, \"expect\": {\"logNoErrors\": true}, \"within\": 2.5, \"note\": \"go\"}\r\n"
                                     "{\"method\":\"step\"}";
        const auto scenario = ParseScenario(kText);
        ASSERT_TRUE(scenario.has_value()) << scenario.error().message.c_str();
        EXPECT_EQ(scenario->header.app, "Player");
        EXPECT_EQ(scenario->header.scene, String("Level"));
        EXPECT_EQ(scenario->header.state, String("states/a.state.xml"));
        EXPECT_EQ(scenario->header.maxFrameMs, 33.5);
        EXPECT_FALSE(scenario->header.title);
        ASSERT_EQ(scenario->steps.size(), 2u);
        const ScenarioStep& click = scenario->steps[0];
        EXPECT_EQ(click.line, 3u);
        EXPECT_EQ(click.method, "ui_click");
        EXPECT_EQ(click.params, "{\"name\": \"start\"}");
        EXPECT_EQ(click.expect, "{\"logNoErrors\": true}");
        EXPECT_EQ(click.within, 2.5);
        EXPECT_EQ(click.note, String("go"));
        EXPECT_EQ(scenario->steps[1].line, 4u);
        EXPECT_TRUE(scenario->steps[1].params.empty());
        EXPECT_TRUE(scenario->steps[1].expect.empty());

        const String written = WriteScenario(*scenario);
        const auto again = ParseScenario(written);
        ASSERT_TRUE(again.has_value()) << again.error().message.c_str();
        EXPECT_EQ(WriteScenario(*again), written);
    }

    TEST(ScenarioExpectFileTest, WhatTheFormatDoesNotAllowIsRefusedWithItsLine) {
        struct Case {
            StringView step;
            StringView reason;
        };
        const Case cases[] = {
            {R"(not json)", "not JSON"},
            {R"([1])", "a line has to be a JSON object"},
            {R"({"params":{}})", "needs \"method\""},
            {R"({"method":"step","extra":1})", "unknown member \"extra\""},
            {R"({"method":"step","params":null})", "\"params\" has to be an object"},
            {R"({"method":"step","expect":null})", "\"expect\" has to be an object"},
            {R"({"method":"step","note":1})", "\"note\" has to be a string"},
            {R"({"method":"step","within":0})", "\"within\""},
            {R"({"method":"step","within":301})", "\"within\""},
            {R"({"method":"step","expect":{"equals":{}}})", "unknown member \"equals\""},
            {R"({"method":"step","expect":{"error":1}})", "expect.error"},
            {R"({"method":"step","expect":{"equal":[]}})", "expect.equal"},
            {R"({"method":"step","expect":{"pointers":{"a":1}}})", "expect.pointers"},
            {R"({"method":"step","expect":{"pointers":{"/a~2":1}}})", "expect.pointers"},
            {R"({"method":"step","expect":{"versionStep":1.5}})", "expect.versionStep"},
            {R"({"method":"step","expect":{"logClean":1}})", "expect.logClean"},
            {R"({"method":"step","expect":{"logNoErrors":"yes"}})", "expect.logNoErrors"},
            {R"({"method":"step","expect":{"event":{}}})", "expect.event needs \"name\""},
            {R"({"method":"step","expect":{"event":{"name":"a","timeout":-1}}})", "expect.event.timeout"},
            {R"({"method":"step","expect":{"find":{}}})", "expect.find"},
            {R"({"method":"step","expect":{"find":[{"where":{}}]}})", "needs \"where\""},
            {R"({"method":"step","expect":{"find":[{"where":{"a":1},"count":-1}]}})", "expect.find.count"},
            {R"({"method":"step","expect":{"find":[{"where":{"a":1},"count":0,"equal":{"b":1}}]}})", "takes no \"equal\""},
            {R"({"method":"step","expect":{"atMost":{"/a":"1"}}})", "expect.atMost takes numbers"},
            {R"({"method":"step","expect":{"atLeast":{"/a":1e999}}})", "expect.atLeast takes numbers"},
            {R"({"method":"step","expect":{"reference":{"png":"a.png"}}})", "expect.reference belongs to"},
            {R"({"method":"screenshot","expect":{"reference":{"png":"../a.png"}}})", "inside the scenario's folder"},
            {R"({"method":"screenshot","expect":{"reference":{"png":"/a.png"}}})", "inside the scenario's folder"},
            {R"({"method":"screenshot","expect":{"reference":{"png":"other.jsonl"}}})", "has to end in .png"},
            {R"({"method":"screenshot","expect":{"reference":{"png":"a.png","threshold":256}}})", "expect.reference.threshold"},
            {R"({"method":"screenshot","expect":{"reference":{"png":"a.png","maxShare":2}}})", "expect.reference.maxShare"},
            {R"({"method":"screenshot","expect":{"reference":{"png":"a.png","region":[0,0,1]}}})", "expect.reference.region"},
        };
        for (const Case& refused : cases) {
            SCOPED_TRACE(String(refused.step.begin(), refused.step.end()).c_str());
            const String text = "{{\"scenario\":1,\"app\":\"a\"}}\n\n{}\n"_format(refused.step);
            const auto scenario = ParseScenario(text);
            ASSERT_FALSE(scenario.has_value());
            EXPECT_EQ(scenario.error().line, 3u);
            EXPECT_NE(scenario.error().message.find(String(refused.reason.begin(), refused.reason.end())), String::npos) << scenario.error().message.c_str();
        }
    }

    TEST(ScenarioExpectFileTest, AHeaderAndTheLimitsAreChecked) {
        const auto reason = [](StringView text) {
            const auto scenario = ParseScenario(text);
            return scenario ? String() : DescribeScenarioError("a.jsonl", scenario.error());
        };
        EXPECT_TRUE(StringView(reason("")).starts_with("a.jsonl: the file is empty"));
        EXPECT_TRUE(StringView(reason("{\"method\":\"step\"}")).starts_with("a.jsonl:1: unknown member \"method\""));
        EXPECT_NE(reason("{\"scenario\":2,\"app\":\"a\"}").find("version 2 is not known"), String::npos);
        EXPECT_NE(reason("{\"scenario\":1}").find("\"app\""), String::npos);
        EXPECT_NE(reason("{\"scenario\":1,\"app\":\"a\",\"flags\":[1]}").find("\"flags\""), String::npos);
        EXPECT_NE(reason("{\"scenario\":1,\"app\":\"a\",\"state\":\"../a.state.xml\"}").find("\"state\""), String::npos);
        EXPECT_NE(reason("{\"scenario\":1,\"app\":\"a\",\"scene\":\"\"}").find("\"scene\""), String::npos);
        EXPECT_NE(reason("{\"scenario\":1,\"app\":\"a\",\"maxFrameMs\":0}").find("\"maxFrameMs\""), String::npos);

        String longLine = "{\"scenario\":1,\"app\":\"a\"}\n";
        longLine.append(ScenarioLimits::kMaxLineBytes + 1, ' ');
        longLine += "{}";
        EXPECT_FALSE(ParseScenario(longLine).has_value());

        String manySteps = "{\"scenario\":1,\"app\":\"a\"}\n";
        for (size_t i = 0; i < ScenarioLimits::kMaxSteps; ++i) {
            manySteps += "{\"method\":\"step\"}\n";
        }
        EXPECT_TRUE(ParseScenario(manySteps).has_value());
        manySteps += "{\"method\":\"step\"}\n";
        EXPECT_FALSE(ParseScenario(manySteps).has_value());

        const String huge(ScenarioLimits::kMaxFileBytes + 1, '\n');
        EXPECT_FALSE(ParseScenario(huge).has_value());
    }

}  // namespace BECore::Tests
