#include "ScenarioAnswers.h"

#include <Generated/ScenarioAnswers.gen.hpp>

namespace BECore {

    namespace {

        Optional<String> TextOrNone(const String& text) {
            if (text.empty()) {
                return std::nullopt;
            }
            return text;
        }

        ScenarioResultAnswer MakeResult(const ScenarioResult& result) {
            ScenarioResultAnswer answer;
            answer.frames = result.frames;
            answer.name = result.name;
            answer.passed = result.passed;
            answer.seconds = result.seconds;
            answer.worstFrameMs = result.worstFrameMs;
            if (!result.pictures.empty()) {
                answer.pictures = result.pictures;
            }
            if (!result.updatedReferences.empty()) {
                answer.updated = result.updatedReferences;
            }
            if (result.failure) {
                const ScenarioLineReport& failure = *result.failure;
                answer.actual = TextOrNone(failure.actual);
                answer.error = TextOrNone(failure.error);
                answer.expectation = TextOrNone(failure.expectation);
                answer.expected = TextOrNone(failure.expected);
                answer.line = failure.line;
                answer.method = TextOrNone(failure.method);
                answer.params = TextOrNone(failure.params);
            }
            if (!result.logErrors.empty()) {
                answer.log = result.logErrors;
            }
            return answer;
        }

    }  // namespace

    ScenarioReportAnswer MakeScenarioReportAnswer(const ScenarioReport& report, size_t finished) {
        ScenarioReportAnswer answer;
        answer.cancelled = report.cancelled;
        answer.scenarios.reserve(finished);
        for (size_t i = 0; i < finished && i < report.scenarios.size(); ++i) {
            const ScenarioResult& result = report.scenarios[i];
            ++(result.passed ? answer.passed : answer.failed);
            answer.scenarios.push_back(MakeResult(result));
        }
        return answer;
    }

}  // namespace BECore
