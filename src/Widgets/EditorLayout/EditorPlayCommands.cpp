#include "EditorPlayCommands.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/PlaySession.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Save/ScriptStore.h>
#include <BECore/Time/PlayPause.h>
#include <BECore/Time/Time.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Feedback/ToastEvents.h>

namespace BECore {

    namespace {

        /// One of the two editor commands over the state dump methods
        struct StateCommand {
            StringView method;
            StringView title;  ///< a static text, which the reply that comes later reads
            StringView done;
        };

        constexpr StateCommand kSaveState{"state_dump", "Save State", "State saved"};
        constexpr StateCommand kLoadState{"state_load", "Load State", "State loaded"};

        void RefuseStateCommand(StringView title, StringView reason) {
            const String text = Format("{}: {}", title, reason);
            LOG_WARNING("{}", text);
            EditorToastEvent::Emit(ToastLevel::Error, text);
        }

        void ShowStateAnswer(const StateCommand& command, StringView path, StringView answer) {
            JsonTape tape;
            if (!tape.Parse(answer)) {
                RefuseStateCommand(command.title, "the answer could not be read");
                return;
            }
            const JsonView reply(tape, 0);
            if (!GetParamBool(reply, "ok").value_or(false)) {
                const Optional<JsonView> error = FindParam(reply, "error");
                const String message = error ? GetParamString(*error, "message").value_or(String()) : String();
                RefuseStateCommand(command.title, message);
                return;
            }
            size_t unsaved = 0;
            const Optional<JsonView> result = FindParam(reply, "result");
            if (const Optional<JsonView> rows = result ? FindParam(*result, "unsaved") : Optional<JsonView>{}) {
                for (const JsonView row : rows->Items()) {
                    LOG_INFO("{}: not saved: {}: {}", command.title, GetParamString(row, "what").value_or(String()), GetParamString(row, "why").value_or(String()));
                    ++unsaved;
                }
            }
            LOG_INFO("{}: '{}'", command.title, path);
            EditorToastEvent::Emit(ToastLevel::Success, Format("{}, {} not saved (see the log)", command.done, unsaved));
        }

        /// Through the control service and not the dump itself: the method knows the safe point of the frame and when to refuse
        void PostStateCommand(const StateCommand& command, StringView argument) {
            String path(argument.data(), argument.size());
            if (path.empty()) {
                const Path folder = EditorUserDirectory();
                if (folder.Empty()) {
                    RefuseStateCommand(command.title, "the editor has no folder of its own for the file");
                    return;
                }
                // A folder that cannot be made shows as the method's own error of the disk
                if (const auto made = CreateDirectories(folder.View()); !made) {
                    LOG_WARNING("{}: {}", command.title, made.error());
                }
                const Path file = folder / kQuickSaveStateFileName;
                path.assign(file.View().data(), file.View().size());
            }

            String request;
            JsonWriter writer(request);
            writer.BeginObject();
            writer.Member("id", 1);
            writer.Member("method", command.method);
            writer.Key("params");
            writer.BeginObject();
            writer.Member("path", StringView(path));
            writer.EndObject();
            writer.EndObject();
            CoreManager::GetControlService().Post(request, [&command, path = std::move(path)](const String& answer) { ShowStateAnswer(command, path, answer); });
        }

    }  // namespace

    EditorPlayModel ReadEditorPlayModel() {
        EditorPlayModel model;
        model.Sync(CoreManager::GetPlaySession().IsEditing(), CoreManager::GetPause().IsPaused(), CoreManager::GetTime().GetTimeScale());
        return model;
    }

    namespace {

        /// A command is emitted inside the request that asked for it: a client's plays and clears its own values, never the person's
        bool IsAskedByClient() {
            return CoreManager::GetControlService().GetCurrentClient() != nullptr;
        }

    }  // namespace

    void PlayOnTestValuesBeforeClientModeSwitch() {
        PlaySession& session = CoreManager::GetPlaySession();
        if (IsAskedByClient() && session.IsEditing()) {
            session.RequestPlay(ScriptStoreSide::Test);
        }
    }

    bool RunEditorPlayCommand(PoolString id, StringView argument) {
        using namespace EditorCommandIds;
        const EditorPlayModel model = ReadEditorPlayModel();
        PlayPause& pause = CoreManager::GetPause();
        if (id == kPlayPlay) {
            PlaySession& session = CoreManager::GetPlaySession();
            if (session.IsEditing()) {
                session.RequestPlay(IsAskedByClient() ? ScriptStoreSide::Test : ScriptStoreSide::Person);
            } else {
                session.RequestStop();
            }
        } else if (id == kPlayPause) {
            const bool resume = model.GetState() == EditorPlayState::Paused;
            // A manual clock is a pause that only `step` advances
            if (model.CanPause() && !(resume && CoreManager::GetControlService().IsManualClock())) {
                pause.SetPaused(!resume);
            }
        } else if (id == kPlayStep) {
            if (model.CanStep()) {
                pause.RequestSteps(1, kDefaultStepSeconds);
            }
        } else if (id == kPlayTimeScale) {
            const Optional<double> scale = StringUtils::ParseNumber<double>(argument);
            if (model.CanSetSpeed() && scale && *scale >= Time::kMinTimeScale && *scale <= Time::kMaxTimeScale) {
                CoreManager::GetTime().SetTimeScale(*scale);
            }
        } else if (id == kPlayClearSaves) {
            ScriptStore& store = CoreManager::GetScriptStore();
            store.Clear(IsAskedByClient() ? ScriptStoreSide::Test : store.GetSide());
        } else if (id == kPlaySaveState) {
            PostStateCommand(kSaveState, argument);
        } else if (id == kPlayLoadState) {
            PostStateCommand(kLoadState, argument);
        } else {
            return false;
        }
        return true;
    }

}  // namespace BECore
