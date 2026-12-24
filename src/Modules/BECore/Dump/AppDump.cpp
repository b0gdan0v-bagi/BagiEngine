#include "AppDump.h"

#include <BECore/Animation/TweenManager.h>
#include <BECore/Audio/AudioManager.h>
#include <BECore/Dump/RunDump.h>
#include <BECore/Dump/SceneDump.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Time/PlayPause.h>
#include <TaskSystem/TaskManager.h>

namespace BECore {

    namespace {

        /// What no dump holds, whatever the app does: a row is written whether or not the app has any of it
        struct Standing {
            StringView what;
            StringView why;
        };

        constexpr Standing kStandingUnsaved[] = {
            {"physics solver state",
             "a load makes the bodies anew: touching pairs begin again, so their contact actions are sent again, sleep and joint zero angles start over, ropes are laid anew and a character "
             "finds its ground again"},
            {"script state", "scripts start again, and what `start` spawns is made a second time"},
            {"script globals and bagi.store", "a dump holds nodes, not what a script or the store keeps"},
            {"component state outside reflected fields",
             "a component keeps only what it saves beside its reflected fields, so particles start over, and nodes it makes after it is attached are made a second "
             "time unless it takes them back"},
            {"the app's own state", "nothing asks the app for what it holds outside its nodes"},
            {"held input", "by design: a load releases what is held"},
            {"canvas elements made by code", "a dump holds them only as the component's fields do"},
        };

        void Add(Vector<StateDumpUnsaved>& rows, StringView what, String why) {
            rows.push_back({String(what.data(), what.size()), eastl::move(why)});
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

    StateDump CaptureStateDump(StringView app, const SceneManager& scenes) {
        StateDump dump;
        dump.app.assign(app.data(), app.size());
        const size_t restartedTweens = AppendSceneDump(dump.body, scenes, dump.unsaved);
        AppendRunDump(dump.body);
        AppendUnsaved(dump.unsaved, restartedTweens);
        return dump;
    }

    std::expected<Vector<StateDumpUnsaved>, StateDumpError> LoadStateDump(const StateDump& dump, PlaySession& session) {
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
        return lost;
    }

}  // namespace BECore
