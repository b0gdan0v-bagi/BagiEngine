#pragma once

#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Telemetry/ITelemetryHost.h>
#include <BECore/Telemetry/ITelemetryTransport.h>
#include <BECore/Telemetry/Telemetry.h>
#include <BECore/Types/Types.h>
#include <chrono>
#include <cstdint>

// The codegen of this header is included by TelemetryTest.cpp alone: it holds definitions, so a second include would not link

namespace BECore::Tests {

    struct TelemetryTestLevel {
        BE_EVENT(TelemetryTestLevel)
        BE_REFLECT_FIELD int32_t level = 0;
        BE_REFLECT_FIELD String name;
    };

    /// A receiver a test drives by hand: every Start is kept, and Poll answers `answer`
    class FakeTelemetryTransport final : public ITelemetryTransport {
    public:
        struct Post {
            TelemetryPieceKind kind = TelemetryPieceKind::Events;
            String stream;
            uint32_t index = 0;
            String bytes;
        };

        void Start(const TelemetryPiece& piece) override {
            posts.push_back(Post{.kind = piece.kind, .stream = piece.stream, .index = piece.index, .bytes = piece.bytes});
        }

        TelemetryPostResult Poll() override {
            if (answer == TelemetryPostResult::Sent) {
                delivered.push_back(posts.back());
            }
            return answer;
        }

        TelemetryPostResult answer = TelemetryPostResult::Sent;
        Vector<Post> posts;
        Vector<Post> delivered;
    };

    /// Hands a fake to the channel, which owns it from then on
    inline FakeTelemetryTransport& SetFakeTransport(Telemetry& telemetry) {
        UniquePtr<FakeTelemetryTransport> transport = MakeUnique<FakeTelemetryTransport>();
        FakeTelemetryTransport& fake = *transport;
        telemetry.SetTransport(std::move(transport));
        return fake;
    }

    /// A program a test sets up: it offers `state` as its app's, and its pictures are as many bytes as the test says
    class FakeTelemetryHost final : public ITelemetryHost {
    public:
        bool WriteState(JsonWriter& writer) override {
            writer.BeginObject();
            if (state.empty()) {
                return false;
            }
            writer.Member("note", StringView(state));
            writer.EndObject();
            return true;
        }

        Vector<uint8_t> EncodePng(const PixelBuffer&, uint32_t maxSide) override {
            sides.push_back(maxSide);
            return Vector<uint8_t>(maxSide == kTelemetryScreenshotSide ? largeBytes : smallBytes, uint8_t{'p'});
        }

        String state;
        size_t largeBytes = 32;
        size_t smallBytes = 16;
        Vector<uint32_t> sides;
    };

    /// A clock a test moves by hand; it outlives the channel that reads it
    struct TelemetryTestClock {
        Telemetry::Clock::time_point now{std::chrono::hours(1)};

        void Advance(std::chrono::milliseconds step) {
            now += step;
        }
    };

    inline TelemetryOptions MakeTelemetryOptions(TelemetryTestClock& clock, const TelemetryLimits& limits = {}, const Path& directory = {}) {
        return TelemetryOptions{.directory = directory, .app = "TestApp", .appVersion = "1.2.3", .limits = limits, .clock = [&clock] { return clock.now; }};
    }

}  // namespace BECore::Tests
