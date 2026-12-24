#include "AppDump.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Dump/RunDump.h>
#include <BECore/Dump/SceneDump.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        constexpr StringView kAppStateRow = "the app's own state";

        /// What no dump holds, whatever the app does: a row is written whether or not the app has any of it
        struct Standing {
            StringView what;
            StringView why;
        };

        constexpr Standing kStandingUnsaved[] = {
            {"physics solver state",
             "a load makes the bodies anew: touching pairs begin again, so their contact actions are sent again, sleep and joint zero angles start over, ropes are laid anew and a character "
             "finds its ground again"},
            {"script globals and bagi.store", "a dump holds nodes and what `save` gives, so these stay as they are at the load"},
            {"component state outside reflected fields",
             "a component keeps only what it saves beside its reflected fields, so particles start over, and nodes it makes after it is attached are made a second "
             "time unless it takes them back"},
            {"chart data", "a load empties the series and grids of `bagi.charts`, and what feeds them fills them again"},
            {"held input", "by design: a load releases what is held"},
            {"canvas elements made by code", "a dump holds them only as the component's fields do"},
        };

        void Add(Vector<StateDumpUnsaved>& rows, StringView what, String why) {
            rows.push_back({String(what.data(), what.size()), eastl::move(why)});
        }

        void AppendAppState(StateDump& dump, FunctionRef<bool(ISerializer&)> save) {
            XmlSerializer serializer;
            if (!save(serializer)) {
                Add(dump.unsaved, kAppStateRow, "the app has no hook for it, so what it holds outside its nodes stays as it is at the load");
                return;
            }
            dump.body.append_copy(serializer.GetRootNode()).set_name(kStateDumpAppPart);
        }

        /// Strict as the read of a run state, but on the live app, which has no detached form: what is wrong is a row, not a refusal
        void LoadAppState(pugi::xml_node part, FunctionRef<bool(IDeserializer&)> load, Vector<StateDumpUnsaved>& lost) {
            pugi::xml_document alone;
            XmlDeserializer reader;
            reader.SetStrictValues(true);
            reader.SetStrictLayout(true);
            reader.SetDiagnostics(DiagnosticsMode::Error);
            reader.SetAttributeChecks(false);
            const bool taken = reader.LoadFromXmlNode(XmlNode{alone.append_copy(part)}) && load(reader);
            reader.FinishLoad();
            if (reader.HasErrors()) {
                const DeserializeError& error = reader.GetErrors().front();
                Add(lost, kAppStateRow, Format("the data of the dump does not read at '{}': {}", error.path, error.errorMessage));
            } else if (!taken) {
                Add(lost, kAppStateRow, "the app did not take the data of the dump");
            }
        }

        void AppendUnsaved(Vector<StateDumpUnsaved>& rows, size_t restartedTweens) {
            if (const size_t tweens = CoreManager::GetTweens().GetActiveCount(); tweens > restartedTweens) {
                Add(rows, "tweens", Format("by design: a load ends {} of those that run", tweens - restartedTweens));
            }
            const AudioManager& audio = CoreManager::GetAudio();
            const uint32_t sounds = audio.GetPlayingCount();
            const bool music = audio.GetMusicState().playing;
            if (sounds > 0 || music) {
                Add(rows, "sounds and music", Format("a load stops what plays: sounds {}, music {}", sounds, music ? 1 : 0));
            }
            if (const TaskScheduler* scheduler = CoreManager::GetTaskManager().GetScheduler()) {
                if (const size_t delayed = scheduler->GetDelayedTaskCount(); delayed > 0) {
                    Add(rows, "delayed tasks", Format("by design: {} wait, and those whose owner a load leaves alive keep running", delayed));
                }
            }
            for (const Standing& row : kStandingUnsaved) {
                Add(rows, row.what, String(row.why.data(), row.why.size()));
            }
        }

    }  // namespace

    StateDump CaptureStateDump(StringView app, const SceneManager& scenes, FunctionRef<bool(ISerializer&)> saveApp) {
        StateDump dump;
        dump.app.assign(app.data(), app.size());
        const size_t restartedTweens = AppendSceneDump(dump.body, scenes, dump.unsaved);
        AppendRunDump(dump.body);
        AppendAppState(dump, saveApp);
        AppendUnsaved(dump.unsaved, restartedTweens);
        return dump;
    }

    std::expected<Vector<StateDumpUnsaved>, StateDumpError> LoadStateDump(const StateDump& dump, PlaySession& session, FunctionRef<bool(IDeserializer&)> loadApp) {
        const auto scenes = SceneDump::Read(dump.body);
        if (!scenes) {
            return std::unexpected(scenes.error());
        }
        const auto run = RunDump::Read(dump.body);
        if (!run) {
            return std::unexpected(run.error());
        }
        const SceneManager* const loaded = CoreManager::FindSceneManager();
        if (loaded == nullptr) {
            return RefuseStateDump("no scenes are loaded to take the dump");
        }
        if (const auto checked = scenes->CheckLoaded(*loaded); !checked) {
            return std::unexpected(checked.error());
        }

        // A restart releases the pause; the whole of it, so that steps asked for stay asked for
        PlayPause& pause = CoreManager::GetPause();
        const PlayPause before = pause;
        bool complete = true;
        const bool restarted = session.RestartRunWith([&](SceneManager& live) {
            run->ApplyClock();
            complete = scenes->Apply(live);
            return complete;
        });
        if (!restarted) {
            return RefuseStateDump("nothing is playing to take the dump");
        }
        run->ApplyUi();
        pause = before;
        Vector<StateDumpUnsaved> lost;
        if (!complete) {
            Add(lost, "nodes", "some nodes of the dump could not be made and are not there; the log names them");
        }
        if (const pugi::xml_node part = dump.body.child(kStateDumpAppPart)) {
            LoadAppState(part, loadApp, lost);
        }
        return lost;
    }

}  // namespace BECore
