#include "Telemetry.h"

#include <BECore/Control/JsonWriter.h>
#include <BECore/Utils/EngineVersion.h>
#include <SDL3/SDL_platform.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kStartEventName = "start";

        /// 128 random bits as 32 lower-case hex digits: the shape a receiver accepts for a stream and an install
        String MakeRandomId() {
            std::random_device device;  //-NoStd: an id must differ between runs; BECore/Random is the seeded, reproducible generator
            String id;
            for (int word = 0; word < 4; ++word) {
                AppendFormat(id, "{:08x}", static_cast<uint32_t>(device()));
            }
            return id;
        }

    }  // namespace

    Telemetry::Telemetry() : _stream(MakeRandomId()) {}

    void Telemetry::Open(TelemetryOptions options) {
        _app = std::move(options.app);
        _appVersion = std::move(options.appVersion);
        _limits = options.limits;
        _clock = std::move(options.clock);
        if (!_sessionStart) {
            _sessionStart = Now();
            _startedUnixSeconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        }
        _line.reserve(_limits.pieceBytes);
        _piece.reserve(_limits.pieceBytes);
        _open = true;
    }

    void Telemetry::SetConsent(TelemetryConsent consent) {
        if (!_open) {
            LOG_WARNING("[Telemetry] consent {} ignored: the channel is not open", EnumUtils<TelemetryConsent>::ToString(consent));
            return;
        }
        _consent = consent;
        if (consent != TelemetryConsent::Granted) {
            DropQueued();
        } else if (_install.empty()) {
            _install = MakeRandomId();
        }
    }

    Telemetry::Clock::time_point Telemetry::Now() {
        return _clock ? _clock() : Clock::now();
    }

    void Telemetry::SendRecord(StringView name, FunctionRef<void(JsonWriter&)> writeData) {
        const auto sinceStart = std::chrono::floor<std::chrono::milliseconds>(Now() - *_sessionStart);
        _line.clear();
        JsonWriter writer(_line);
        writer.BeginObject();
        writer.Member("event", name);
        writer.Member("t", std::chrono::duration<double>(sinceStart).count());
        writer.Key("data");
        writeData(writer);
        writer.EndObject();
        if (!writer.IsComplete()) {
            ++_dropped;
            return;
        }
        _line.push_back('\n');
        AppendLine();
    }

    void Telemetry::AppendLine() {
        if (_pieceEvents == 0) {
            StartPiece();
        } else if (_piece.size() + _line.size() > _limits.pieceBytes) {
            Seal();
            StartPiece();
        }
        if (_piece.size() + _line.size() > _limits.pieceBytes) {
            _piece.clear();
            ++_dropped;
            return;
        }
        _piece.append(_line);
        ++_pieceEvents;
    }

    void Telemetry::StartPiece() {
        _piece.clear();
        JsonWriter writer(_piece);
        writer.BeginObject();
        writer.Member("event", kStartEventName);
        writer.Member("version", kTelemetryFormatVersion);
        writer.Member("stream", StringView(_stream));
        writer.Member("index", _nextIndex);
        writer.Member("install", StringView(_install));
        writer.Member("app", StringView(_app));
        writer.Member("appVersion", StringView(_appVersion));
        writer.Member("engine", kEngineVersion);
        writer.Member("platform", StringView(SDL_GetPlatform()));
        writer.Member("started", _startedUnixSeconds);
        writer.Member("dropped", _dropped);
        writer.EndObject();
        _piece.push_back('\n');
    }

    void Telemetry::Flush() {
        Seal();
    }

    void Telemetry::Seal() {
        if (_pieceEvents == 0) {
            return;
        }
        _sealed.push_back(TelemetryPiece{.stream = _stream, .index = _nextIndex, .events = _pieceEvents, .bytes = _piece});
        _sealedBytes += _piece.size();
        ++_nextIndex;
        _piece.clear();
        _pieceEvents = 0;
        TrimToCap();
    }

    void Telemetry::TrimToCap() {
        while (_sealedBytes > _limits.storedBytes && !_sealed.empty()) {
            const TelemetryPiece& oldest = _sealed.front();
            _sealedBytes -= oldest.bytes.size();
            _dropped += oldest.events;
            _sealed.erase(_sealed.begin());
        }
    }

    void Telemetry::DropQueued() {
        _piece.clear();
        _pieceEvents = 0;
        _sealed.clear();
        _sealedBytes = 0;
    }

}  // namespace BECore
