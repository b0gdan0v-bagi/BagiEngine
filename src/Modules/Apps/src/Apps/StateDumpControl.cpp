#include "StateDumpControl.h"

#include <Apps/AppControl.h>
#include <Apps/AppManager.h>
#include <Apps/SessionRecorder.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Dump/AppDump.h>
#include <BECore/Dump/StateDumpFile.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scenario/ScenarioControl.h>
#include <Generated/StateDumpControl.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kNotPlaying = "not_playing";
        constexpr StringView kDumpVersion = "dump_version";
        constexpr StringView kDumpInvalid = "dump_invalid";
        constexpr StringView kDumpFailed = "dump_failed";

        void Refuse(ControlCall& call, const StateDumpError& error) {
            StringView code = kDumpInvalid;
            if (error.kind == StateDumpErrorKind::VersionMismatch) {
                code = kDumpVersion;
            } else if (error.kind == StateDumpErrorKind::Disk) {
                code = kDumpFailed;
            }
            call.Fail(code, StringView(error.detail));
        }

        /// The `path` of the params; when it names no dump file the call is answered and nothing is returned
        Optional<String> ReadDumpPath(ControlCall& call) {
            Optional<String> path = GetParamString(call.Params(), "path");
            if (!path || !IsStateDumpPath(*path)) {
                call.Fail(ControlErrors::kInvalidParams, Format("'path' has to name a file that ends in {}", kStateDumpExtension));
                return {};
            }
            return path;
        }

        /// The app a dump is taken of or loaded over; without a running one the call is answered and null is returned
        IApp* FindPlayingApp(ControlCall& call) {
            // Asked first: no app is active while the scenes are edited, which `play` mends and another app does not
            if (CoreManager::GetPlaySession().IsEditing()) {
                call.Fail(kNotPlaying, "the scenes are edited: a dump is of a running app, `play` it first");
                return nullptr;
            }
            IApp* const app = AppManager::GetInstance().GetActive();
            if (app == nullptr) {
                call.Fail(MakeNoActiveAppError());
            }
            return app;
        }

        void Reply(ControlCall& call, PoolString app, Optional<StringView> path, const StateDump& dump) {
            StateDumpAnswer answer;
            answer.app = app;
            if (path) {
                answer.path.emplace(*path);
            }
            answer.unsaved.reserve(dump.unsaved.size());
            for (const StateDumpUnsaved& row : dump.unsaved) {
                StateDumpRowAnswer& written = answer.unsaved.emplace_back();
                written.what = TextView(StringView(row.what));
                written.why = TextView(StringView(row.why));
            }
            call.ReplyObject(answer);
        }

        void DumpState(ControlCall& call, StringView path) {
            IApp* const app = FindPlayingApp(call);
            if (app == nullptr) {
                return;
            }
            const PoolString name = app->GetName();
            const StateDump dump = CaptureStateDump(name.ToStringView(), CoreManager::GetSceneManager(), [app](ISerializer& serializer) { return app->SaveRunState(serializer); });
            if (const auto written = WriteStateDump(path, dump); !written) {
                Refuse(call, written.error());
                return;
            }
            Reply(call, name, path, dump);
        }

        void HandleStateDump(ControlCall& call, const ControlService& service) {
            Optional<String> path = ReadDumpPath(call);
            if (!path) {
                return;
            }
            if (service.IsManualClock()) {
                DumpState(call, *path);  // no frame is in progress, and a deferred call would step one
                return;
            }
            // The frame in progress has moved the clock and not yet the scenes: the two agree when it has ended
            call.DeferFrames(1, [path = std::move(*path)](ControlCall& again) { DumpState(again, path); });
        }

        void HandleStateLoad(ControlCall& call, const ScenarioControl* scenarios) {
            const Optional<String> path = ReadDumpPath(call);
            if (!path) {
                return;
            }
            // A file of a recording says what follows from each call, which a jump to another moment breaks
            if (SessionRecorder::GetInstance().IsRecording()) {
                call.Fail(ControlErrors::kInvalidParams, "a recording is running: stop it before a load");
                return;
            }
            // Likewise the lines of a scenario follow from each other, and a load is not one of them
            if ((scenarios != nullptr ? *scenarios : CoreManager::GetScenarios()).IsRecording()) {
                call.Fail(ControlErrors::kInvalidParams, "a scenario is being recorded: stop it before a load");
                return;
            }
            IApp* const app = FindPlayingApp(call);
            if (app == nullptr) {
                return;
            }
            const PoolString name = app->GetName();
            auto dump = ReadStateDump(*path, name.ToStringView());
            if (!dump) {
                Refuse(call, dump.error());
                return;
            }
            auto lost = LoadStateDump(*dump, CoreManager::GetPlaySession(), [app](IDeserializer& deserializer) { return app->LoadRunState(deserializer); });
            if (!lost) {
                Refuse(call, lost.error());
                return;
            }
            for (StateDumpUnsaved& row : *lost) {
                dump->unsaved.push_back(eastl::move(row));
            }
            Reply(call, name, {}, *dump);
        }

    }  // namespace

    void RegisterStateDumpControl(ControlService& service, const ScenarioControl* scenarios) {
        service.RegisterHandler("state_dump", [&service](ControlCall& call) { HandleStateDump(call, service); });
        service.RegisterHandler("state_load", [scenarios](ControlCall& call) { HandleStateLoad(call, scenarios); });

        service.DescribeMethod("state_dump",
                               {"Writes the moment of the running app to a file: scenes, clock, UI variables, windows and what the app saves itself; the answer lists what the file does not hold",
                                {{"path", "string", true, Format("The file to write on the host the app runs on, ending in {}; an existing file is replaced", kStateDumpExtension)}}});
        service.DescribeMethod("state_load", {"Loads a file of state_dump over the running app, which goes on from that moment; the answer lists what the file does not hold",
                                              {{"path", "string", true, Format("The file to read on the host the app runs on, ending in {}", kStateDumpExtension)}},
                                              /*quiet=*/false,
                                              /*movesApp=*/true});
    }

}  // namespace BECore
