#include "SceneControlUndo.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneControlUndoAnswers.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/DocumentUndoControl.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/SceneControlUndoAnswers.gen.hpp>

namespace BECore {

    namespace {

        /// The newest steps `history` lists when the client names no limit
        constexpr size_t kDefaultHistorySteps = 50;

        /// The fields a step of `history` lists, and the bytes of each value: a step may hold a whole list or a long text
        constexpr size_t kMaxHistoryEdits = 8;
        constexpr size_t kMaxHistoryValueBytes = 64;

        /// @p text up to kMaxHistoryValueBytes, not cut inside a UTF-8 sequence
        TextView CutValue(StringView text, bool& cut) {
            if (text.size() <= kMaxHistoryValueBytes) {
                return TextView(text);
            }
            cut = true;
            size_t end = kMaxHistoryValueBytes;
            while (end > 0 && (static_cast<uint8_t>(text[end]) & 0xC0U) == 0x80U) {
                --end;
            }
            return TextView(text.substr(0, end));
        }

        /// What the commands of @p step say about the fields they edit. The node and the class are the first command's that has any; the edits listed
        /// are those of that node and class alone, and the others are only counted
        void DescribeStep(const EditStep& step, Scene& scene, SceneHistoryStepAnswer& answer) {
            EditDescription description;
            size_t elsewhere = 0;
            for (const UniquePtr<IEditCommand>& command : step.commands) {
                EditDescription one;
                command->Describe(one);
                // The fields of components alone: what else a command describes is no edit of the answer
                if (one.action != EditAction::Write || one.component.empty() || one.changes.empty()) {
                    continue;
                }
                if (description.component.empty()) {
                    description.node = one.node;
                    description.component = one.component;
                }
                if (one.node != description.node || one.component != description.component) {
                    elsewhere += one.changes.size();
                    continue;
                }
                for (EditDescription::Change& change : one.changes) {
                    description.changes.push_back(eastl::move(change));
                }
            }
            if (description.component.empty()) {
                return;
            }
            answer.component = TextView(description.component);
            if (const SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), description.node)) {
                String path;
                AppendSceneNodePath(path, *node);
                answer.node = eastl::move(path);
            }
            Vector<SceneHistoryEditAnswer> edits;
            for (EditDescription::Change& change : description.changes) {
                if (edits.size() == kMaxHistoryEdits) {
                    break;
                }
                SceneHistoryEditAnswer& edit = edits.emplace_back();
                bool cut = false;
                edit.path = eastl::move(change.path);
                edit.before = CutValue(change.before, cut);
                edit.after = CutValue(change.after, cut);
                if (cut) {
                    edit.truncated = true;
                }
            }
            if (const size_t omitted = description.changes.size() - edits.size() + elsewhere; omitted > 0) {
                answer.editsOmitted = omitted;
            }
            answer.edits = eastl::move(edits);
        }

        /// What the handlers of one registration share
        struct UndoSource : RefCounted {
            UndoSource(SceneProvider provider, SceneEditHistory& edits, DocumentUndoSources openDocuments) : find(std::move(provider)), history(edits), documents(std::move(openDocuments)) {}

            SceneProvider find;
            SceneEditHistory& history;
            DocumentUndoSources documents;
        };

        /// The id of the open document the call's `document` names when it is no scene: nothing when the call is about the active scene, which the id of a scene
        /// document names only by its name
        std::expected<Optional<String>, ControlError> ReadOtherDocument(JsonView params, UndoSource& source) {
            std::expected<Optional<String>, ControlError> id = ReadDocumentParam(params);
            if (!id || !*id) {
                return id;
            }
            const Optional<StringView> sceneName = DocumentIdName(EditorDocumentKind::Scene, **id);
            if (!sceneName) {
                return id;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                return std::unexpected(scene.error());
            }
            if (*sceneName != (*scene)->GetName().ToStringView()) {
                return std::unexpected(
                    MakeControlError(ContentDocumentErrors::kUnknownDocument, Format("'{}' is not the active scene: undo, redo and history keep the steps of the active one", ShownClientText(**id))));
            }
            return Optional<String>{};
        }

        String AuthorOfCurrentCall(const ControlService& service) {
            const ControlClient* const client = service.GetCurrentClient();
            if (client == nullptr) {
                return String(kEditorAuthor);
            }
            return client->GetAuthorName();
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
            const auto other = ReadOtherDocument(call.Params(), source);
            if (!other) {
                call.Fail(other.error());
                return;
            }
            if (*other) {
                StepDocumentHistory(call, source.documents, StringView(**other), *steps, undo);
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
            const auto other = ReadOtherDocument(call.Params(), source);
            if (!other) {
                call.Fail(other.error());
                return;
            }
            if (*other) {
                ListDocumentHistory(call, source.documents, StringView(**other), *limit);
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
                    DescribeStep(step, **scene, answer);
                    answer.WriteJson(writer);
                }
                writer.EndArray();
                writer.Member("truncated", first > 0);
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterSceneUndoControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history, DocumentUndoSources documents) {
        history.SetAuthorSource([&service] { return AuthorOfCurrentCall(service); });

        const IntrusivePtr<UndoSource> source = New<UndoSource>(std::move(activeScene), history, std::move(documents));
        service.RegisterHandler("undo", [source](ControlCall& call) { HandleStepping(call, *source, true); });
        service.RegisterHandler("redo", [source](ControlCall& call) { HandleStepping(call, *source, false); });
        service.RegisterHandler("history", [source](ControlCall& call) { HandleHistory(call, *source); });

        const ControlParamInfo document{"document", "string", false,
                                        "The id of an open document (Editor run mode), as doc_open answers it; without it, or with the id of the active scene's document, the scene"};
        const Vector<ControlParamInfo> stepsParam{{"steps", "integer", false, Format("How many steps, 1 to {}, 1 by default", CommandHistory::kMaxSteps)}, document};
        service.DescribeMethod("undo",
                               {"Takes back the newest steps of the edit history of the active scene, or of the open document the param names (a config, the sprite library, a screen, a node file), "
                                "as Ctrl+Z of the editor does; nothing to take back is applied 0",
                                stepsParam});
        service.DescribeMethod("redo", {"Makes again the steps that an undo took back, in the scene or in the open document the param names; nothing to make again is applied 0", stepsParam});
        service.DescribeMethod("history", {"The newest steps of the edit history of the active scene, or of the open document the param names, oldest first, with who made each",
                                           {{"limit", "integer", false, Format("The most steps to list, 1 to {}, {} by default", CommandHistory::kMaxSteps, kDefaultHistorySteps)}, document},
                                           /*quiet=*/true});
    }

}  // namespace BECore
