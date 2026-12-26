#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// Where and why a scenario failed
    struct ScenarioLineReport {
        uint32_t line = 0;   // of the file; 1 for the header and the start of the run, 0 for the file as a whole
        String method;       // the call that failed, or the one the runner made for the header
        String params;       // cut
        String expectation;  // the member of `expect` or of the header that did not hold
        String expected;
        String actual;
        String error;  // `code: message` of the line's call, when it answered one
    };

    struct ScenarioResult {
        String name;
        bool passed = false;
        uint64_t frames = 0;   // that ended while it ran
        double seconds = 0.0;  // of the wall clock
        Optional<ScenarioLineReport> failure;
        Vector<String> logErrors;          // of a failed one: the first Error lines of its run
        double worstFrameMs = 0.0;         // the longest game frame of its lines; 0 when none ran
        Vector<String> pictures;           // the files of the pictures its lines took, outside the project
        Vector<String> updatedReferences;  // the reference pictures an updating run wrote
    };

    struct ScenarioReport {
        Vector<ScenarioResult> scenarios;  // those that ran, in order
        bool cancelled = false;            // the run ended before its last scenario did
    };

    /// How far a run is
    struct ScenarioProgress {
        size_t scenario = 0;  // the index of the one under way
        size_t scenarioCount = 0;
        size_t step = 0;  // the calls of it that passed
        size_t stepCount = 0;
    };

}  // namespace BECore
