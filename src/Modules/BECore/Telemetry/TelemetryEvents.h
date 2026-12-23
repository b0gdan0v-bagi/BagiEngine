#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// What the session records say about the run. The host fills it: the channel knows no window and no UI
    struct TelemetryEnvironment {
        int32_t windowWidth = 0;  ///< window units
        int32_t windowHeight = 0;
        float pixelDensity = 1.0f;
        float displayScale = 1.0f;
        PoolString language;
    };

    /// The run began: once, at the end of the first frame or at a later grant
    struct TelemetrySessionStarted {
        BE_EVENT(TelemetrySessionStarted)
        BE_REFLECT_FIELD String platform;
        BE_REFLECT_FIELD int32_t windowWidth = 0;
        BE_REFLECT_FIELD int32_t windowHeight = 0;
        BE_REFLECT_FIELD float pixelDensity = 1.0f;
        BE_REFLECT_FIELD float displayScale = 1.0f;
        BE_REFLECT_FIELD PoolString language;
    };

    /// How long the run took to show its first frame; recorded with TelemetrySessionStarted
    struct TelemetrySessionLoaded {
        BE_EVENT(TelemetrySessionLoaded)
        BE_REFLECT_FIELD double seconds = 0.0;
    };

    /// One of the longest frames of a run
    struct TelemetryWorstFrame {
        BE_EVENT(TelemetryWorstFrame)
        BE_REFLECT_FIELD double t = 0.0;  // seconds since the session began, at the frame's end
        BE_REFLECT_FIELD float cpuMs = 0.0f;
        // The stages of FrameStats, in milliseconds
        BE_REFLECT_FIELD float updateMs = 0.0f;
        BE_REFLECT_FIELD float sceneUpdateMs = 0.0f;
        BE_REFLECT_FIELD float renderMs = 0.0f;
        BE_REFLECT_FIELD float sceneDrawMs = 0.0f;
        BE_REFLECT_FIELD float presentMs = 0.0f;
        BE_REFLECT_FIELD float waitMs = 0.0f;
        BE_REFLECT_FIELD float submitMs = 0.0f;
    };

    /// The run so far: recorded at every move to the background and at the close, so the latest one of a stream counts
    struct TelemetrySessionSummary {
        BE_EVENT(TelemetrySessionSummary)
        BE_REFLECT_FIELD double foregroundSeconds = 0.0;
        BE_REFLECT_FIELD uint64_t frames = 0;
        BE_REFLECT_FIELD float p50Ms = 0.0f;  // of the frames' cpuMs, as TelemetryFrameTimes gives them
        BE_REFLECT_FIELD float p95Ms = 0.0f;
        BE_REFLECT_FIELD float p99Ms = 0.0f;
        BE_REFLECT_FIELD Vector<TelemetryWorstFrame> worst;  // the longest first
        BE_REFLECT_FIELD PoolString language;
    };

    /// A crash or a failed assertion of an earlier run, recorded by the run that found its report
    struct TelemetryCrash {
        BE_EVENT(TelemetryCrash)
        BE_REFLECT_FIELD String kind;    // "signal", "exception" (Windows), "assert", "fatal"; a page's: "error", "rejection", "abort"
        BE_REFLECT_FIELD String reason;  // the signal or the exception code; for an assertion its site, expression and message
        BE_REFLECT_FIELD String stream;  // of the run that failed
        BE_REFLECT_FIELD int64_t started = 0;
        BE_REFLECT_FIELD String engine;  // the failed run's build, which the start line of this piece may not be
        BE_REFLECT_FIELD String appVersion;
        BE_REFLECT_FIELD uint32_t contentVersion = 0;
        BE_REFLECT_FIELD String platform;
        BE_REFLECT_FIELD String image;  // load address and build identifier, to read the stack by
        BE_REFLECT_FIELD Vector<String> stack;
        BE_REFLECT_FIELD Vector<String> log;  // the oldest first; the oldest are cut when the record would not fit a piece
    };

    /// A file that came with a feedback: the attachment piece `index` of the record's stream
    struct TelemetryAttachment {
        BE_EVENT(TelemetryAttachment)
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD uint32_t index = 0;
        BE_REFLECT_FIELD uint64_t bytes = 0;
    };

    /// What a player reported from inside the app (Telemetry::SendFeedback)
    struct TelemetryFeedback {
        BE_EVENT(TelemetryFeedback)
        BE_REFLECT_FIELD String text;       // the player's words
        BE_REFLECT_FIELD PoolString scene;  // the active one when the player asked
        BE_REFLECT_FIELD PoolString language;
        BE_REFLECT_FIELD Vector<String> log;  // as TelemetryCrash::log
        BE_REFLECT_FIELD Vector<TelemetryAttachment> attachments;
    };

}  // namespace BECore
