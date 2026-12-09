#include "SceneControlUndo.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneControlUndoAnswers.h>
#include <Generated/SceneControlUndoAnswers.gen.hpp>

namespace BECore {

    namespace {

        /// The newest steps `history` lists when the client names no limit
        constexpr size_t kDefaultHistorySteps = 50;

        /// What the handlers of one registration share
        struct UndoSource : RefCounted {
            UndoSource(SceneProvider provider, SceneEditHistory& edits) : find(std::move(provider)), history(edits) {}

            SceneProvider find;
            SceneEditHistory& history;
        };

        String AuthorOfCurrentCall(const ControlService& service) {
            const ControlClient* const client = service.GetCurrentClient();
            if (client == nullptr) {
                return "editor";
            }
            return client->GetName().empty() ? Format("client {}", client->GetId()) : client->GetName();
        }

        /// The state of the history after the call; a history bound to another scene has nothing to say about this one, so the answer keeps its zeros
        void FillState(SceneUndoAnswer& answer, const SceneEditHistory& history, bool bound) {
            if (!bound) {
                return;
            }
            const CommandHistory& steps = history.GetSteps();
            answer.canRedo = steps.CanRedo();
            answer.canUndo = steps.CanUndo();
            answer.count = steps.GetStepCount();
            answer.dirty = history.IsDirty();
            answer.position = steps.GetPosition();
        }

        void HandleStepping(ControlCall& call, UndoSource& source, bool undo) {
            const auto steps = ReadParamCount(call.Params(), "steps", 1, 1, CommandHistory::kMaxSteps);
            if (!steps) {
                call.Fail(steps.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const bool bound = source.history.IsBoundTo(**scene);
            SceneUndoAnswer answer;
            answer.scene = TextView((*scene)->GetName().ToStringView());
            if (bound) {
                const CommandHistory& stack = source.history.GetSteps();
                const size_t from = stack.GetPosition();
                const size_t target = undo ? from - eastl::min(*steps, from) : eastl::min(from + *steps, stack.GetStepCount());
                // A group opened by code that is no control call (the gate refuses a call while one is open) makes the history answer NothingToDo, which leaves the position where it is
                const EditResult result = target == from ? EditResult::NothingToDo : source.history.JumpTo(**scene, target);
                if (result != EditResult::NothingToDo) {
                    answer.applied = target > from ? target - from : from - target;
                    answer.dropped = result == EditResult::StepDropped;
                }
            }
            FillState(answer, source.history, bound);
            call.ReplyObject(answer);
        }

        void HandleHistory(ControlCall& call, UndoSource& source) {
            const auto limit = ReadParamCount(call.Params(), "limit", kDefaultHistorySteps, 1, CommandHistory::kMaxSteps);
            if (!limit) {
                call.Fail(limit.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const bool bound = source.history.IsBoundTo(**scene);
            const CommandHistory& steps = source.history.GetSteps();
            const size_t count = bound ? steps.GetStepCount() : 0;
            const size_t first = count > *limit ? count - *limit : 0;
            // Keys in byte order, as every hand-written answer has them
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Member("canRedo", bound && steps.CanRedo());
                writer.Member("canUndo", bound && steps.CanUndo());
                writer.Member("count", count);
                writer.Member("dirty", bound && source.history.IsDirty());
                writer.Key("group");
                if (const SceneEditHistory::OpenGroup* const group = bound ? source.history.GetOpenGroup() : nullptr) {
                    writer.BeginObject();
                    writer.Member("author", group->author);
                    writer.Member("edits", group->GetEditCount());
                    writer.Member("label", group->label);
                    writer.Member("owner", group->owner);
                    writer.EndObject();
                } else {
                    writer.Null();
                }
                writer.Member("position", bound ? steps.GetPosition() : size_t{0});
                writer.Key("saved");
                if (const Optional<size_t> saved = bound ? steps.GetSavedPosition() : Optional<size_t>{}) {
                    writer.Value(*saved);
                } else {
                    writer.Null();
                }
                writer.Member("scene", (*scene)->GetName());
                writer.Key("steps");
                writer.BeginArray();
                for (size_t index = first; index < count; ++index) {
                    const EditStep& step = steps.GetStep(index);
                    SceneHistoryStepAnswer answer;
                    answer.applied = index < steps.GetPosition();
                    answer.author = TextView(StringView(step.author));
                    answer.index = index;
                    answer.label = TextView(StringView(step.label));
                    answer.WriteJson(writer);
                }
                writer.EndArray();
                writer.Member("truncated", first > 0);
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterSceneUndoControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history) {
        history.SetAuthorSource([&service] { return AuthorOfCurrentCall(service); });

        const IntrusivePtr<UndoSource> source = New<UndoSource>(std::move(activeScene), history);
        service.RegisterHandler("undo", [source](ControlCall& call) { HandleStepping(call, *source, true); });
        service.RegisterHandler("redo", [source](ControlCall& call) { HandleStepping(call, *source, false); });
        service.RegisterHandler("history", [source](ControlCall& call) { HandleHistory(call, *source); });

        const Vector<ControlParamInfo> stepsParam{{"steps", "integer", false, Format("How many steps, 1 to {}, 1 by default", CommandHistory::kMaxSteps)}};
        service.DescribeMethod("undo", {"Takes back the newest steps of the edit history of the active scene, as Ctrl+Z of the editor does; nothing to take back is applied 0", stepsParam});
        service.DescribeMethod("redo", {"Makes again the steps that an undo took back; nothing to make again is applied 0", stepsParam});
        service.DescribeMethod("history", {"The newest steps of the edit history of the active scene, oldest first, with who made each",
                                           {{"limit", "integer", false, Format("The most steps to list, 1 to {}, {} by default", CommandHistory::kMaxSteps, kDefaultHistorySteps)}},
                                           /*quiet=*/true});
    }

}  // namespace BECore
