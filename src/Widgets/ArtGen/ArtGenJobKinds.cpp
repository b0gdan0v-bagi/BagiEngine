#include "ArtGenJobKinds.h"

#include <BECore/Control/JsonWriter.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuStage.h>

namespace BECore {

    namespace {

        constexpr size_t kStageSize = 96;

        /// The job's line for an order on "My GPU machine": where it is, and what holds it up
        void ReadGpuStage(const ArtGenSession& session, const ArtGenRun& run, String& text) {
            const ArtGenGpuClient* client = session.GetGpuClient();
            char stage[kStageSize] = {};
            FormatArtGenGpuStage(run, client != nullptr ? client->GetOrder().phase : ArtGenGpuPhase::None, stage, sizeof(stage));
            text = static_cast<const char*>(stage);
            if (!run.note.empty()) {
                AppendFormat(text, ": {}", run.note);
            }
        }

        void WriteVariants(JsonWriter& writer, const ArtGenRun& run) {
            writer.Key("variants");
            writer.BeginArray();
            // The first `keptVariants` belong to earlier runs the form asked to keep
            for (size_t i = static_cast<size_t>(run.keptVariants); i < run.variants.size(); ++i) {
                const ArtGenVariant& variant = run.variants[i];
                writer.BeginObject();
                writer.Member("kind", StringView(variant.kind));
                writer.Member("path", StringView(variant.path));
                writer.Member("seed", variant.seed);
                writer.EndObject();
            }
            writer.EndArray();
        }

    }  // namespace

    uint64_t ArtGenRunJobKind::GetOperation() const {
        const ArtGenRun& run = _model.GetSession().GetRun();
        if (run.setName.empty()) {
            _ordinaryRun = run.id;
        }
        return _ordinaryRun;
    }

    bool ArtGenRunJobKind::IsRunning() const {
        return _model.GetSession().IsSingleRunInWork();
    }

    void ArtGenRunJobKind::Read(ControlJobReading& reading) {
        const ArtGenRun& run = _model.GetSession().GetSingleRun();
        switch (run.state) {
            case ArtGenRunState::Idle:
            case ArtGenRunState::Queued:
                reading.state = ControlJobState::Running;
                if (run.target == ArtGenTarget::Gpu) {
                    ReadGpuStage(_model.GetSession(), run, reading.text);
                } else {
                    reading.text = "waiting for the generation service";
                }
                break;
            case ArtGenRunState::Running:
                reading.state = ControlJobState::Running;
                reading.fraction = run.GetFraction();
                if (run.target == ArtGenTarget::Gpu) {
                    ReadGpuStage(_model.GetSession(), run, reading.text);
                } else {
                    reading.text.clear();
                    AppendFormat(reading.text, "image {} of {}, step {} of {}", run.image + 1, run.count, run.step, run.steps);
                }
                break;
            case ArtGenRunState::Done:
                reading.state = ControlJobState::Succeeded;
                reading.text = "done";
                break;
            case ArtGenRunState::Failed:
                reading.state = ControlJobState::Failed;
                reading.error = run.error;
                reading.text = "failed";
                break;
            case ArtGenRunState::Cancelled:
                reading.state = ControlJobState::Cancelled;
                reading.text = "cancelled";
                break;
        }
        const bool ended = reading.state != ControlJobState::Running;
        const bool spent = run.cost && run.cost->spent;
        if (ended && (reading.state == ControlJobState::Succeeded || run.variants.size() > static_cast<size_t>(run.keptVariants) || spent)) {
            JsonWriter writer(reading.result);
            writer.BeginObject();
            if (spent) {
                writer.Member("spent", *run.cost->spent);
            }
            WriteVariants(writer, run);
            writer.EndObject();
        }
    }

    ControlJobLineWindow ArtGenRunJobKind::ReadLines(uint64_t /*from*/, size_t /*max*/, Vector<ControlJobLine>& /*out*/) {
        return {};
    }

    void ArtGenRunJobKind::Cancel() {
        ArtGenSession& session = _model.GetSession();
        if (session.IsSingleRunInWork()) {
            session.Cancel();
        }
    }

    uint64_t ArtGenSetupJobKind::GetOperation() const {
        return _model.GetSession().GetSetup().id;
    }

    bool ArtGenSetupJobKind::IsRunning() const {
        return _model.GetSession().IsSetupBusy();
    }

    void ArtGenSetupJobKind::NoteLine() {
        const ArtGenSetup& setup = _model.GetSession().GetSetup();
        if (setup.id != _seenId) {
            _seenId = setup.id;
            _actionFirst = _next;
            _lastLine.clear();
        }
        if (setup.log.empty() || setup.log == _lastLine) {
            return;
        }
        _lastLine = setup.log;
        _lines.push_back(setup.log);
        ++_next;
        if (_lines.size() > kMaxJobKeptLines) {
            _lines.erase(_lines.begin());
        }
    }

    void ArtGenSetupJobKind::Read(ControlJobReading& reading) {
        NoteLine();
        const ArtGenSetup& setup = _model.GetSession().GetSetup();
        const StringView step = setup.current.empty() ? EnumUtils<ArtGenSetupAction>::ToString(setup.action) : StringView(setup.current);
        reading.text.assign(step.data(), step.size());
        reading.fraction = setup.GetFraction();
        switch (setup.state) {
            case ArtGenSetupState::Idle:
            case ArtGenSetupState::Queued:
            case ArtGenSetupState::Running:
                reading.state = ControlJobState::Running;
                break;
            case ArtGenSetupState::Done:
                reading.state = ControlJobState::Succeeded;
                break;
            case ArtGenSetupState::Failed:
                reading.state = setup.cancelRequested || StringView(setup.error) == ArtGenControl::kSetupCancelledText ? ControlJobState::Cancelled : ControlJobState::Failed;
                reading.error = setup.error;
                break;
        }
        if (reading.state == ControlJobState::Succeeded) {
            JsonWriter writer(reading.result);
            writer.BeginObject();
            writer.Member("action", EnumUtils<ArtGenSetupAction>::ToString(setup.action));
            writer.EndObject();
        }
    }

    ControlJobLineWindow ArtGenSetupJobKind::ReadLines(uint64_t from, size_t max, Vector<ControlJobLine>& out) {
        NoteLine();
        const uint64_t ringFirst = _next - _lines.size();
        const uint64_t oldest = std::max(ringFirst, _actionFirst);
        for (uint64_t n = std::max(from, oldest); n < _next && out.size() < max; ++n) {
            out.push_back({_lines[static_cast<size_t>(n - ringFirst)], String()});
        }
        return {oldest, _next};
    }

    void ArtGenSetupJobKind::Cancel() {
        _model.GetSession().CancelSetup();
    }

}  // namespace BECore
