#include "SceneControlGroup.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlClient.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlGroupAnswers.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/SceneControlGroupAnswers.gen.hpp>

namespace BECore {

    namespace {

        /// The methods that write what a group's commands address, whatever their params. A new method that writes the scene is added here, or a client
        /// could change the scene under another's open group. `doc_set`, `doc_put`, `doc_list_insert` and `doc_list_remove` are not here: they write the scene only for a document of kind `scene`,
        /// which RuleOf reads
        constexpr StringView kWriteMethods[] = {
            "scene_set",         "scene_set_node",    "scene_add_node", "scene_remove_node", "scene_move_node",      "scene_rename_node",   "scene_add_component",  "scene_remove_component",
            "scene_list_insert", "scene_list_remove", "scene_put",      "artgen_accept",     "scene_duplicate_node", "scene_import_layout", "scene_move_component",
        };

        /// The methods no client may call while a group is open, its owner included: an undo would take back what the group's commands address, a save
        /// would write a state that a rollback takes away, `files_apply` takes in files the scenes read, which drops the group, and `asset_delete` looks
        /// for references in saved files only, not in what the group wrote. `undo` and `redo` only while they reach the scene's history, `doc_save` only
        /// for a document the scenes read (a node file or a screen that is saved is taken in by the scenes, which drops the group or its steps); AskGate
        /// reads the `document` of those three. A method that writes a document the scenes read is added there
        constexpr StringView kNeverInGroup[] = {"scene_save", "files_apply", "asset_delete"};

        template <size_t N>
        bool Contains(const StringView (&names)[N], StringView method) {
            for (const StringView name : names) {
                if (name == method) {
                    return true;
                }
            }
            return false;
        }

        /// What the handlers and the gate of one registration share
        struct GroupSource : RefCounted {
            GroupSource(SceneProvider provider, SceneEditHistory& edits) : find(std::move(provider)), history(edits) {}

            SceneProvider find;
            SceneEditHistory& history;
            String ownerName;  // of the client that opened the group, kept because the history knows only its id
            uint64_t ownerId = 0;
        };

        uint64_t IdOf(const ControlClient* client) {
            return client != nullptr ? client->GetId() : 0;
        }

        String NameOf(const ControlClient* client) {
            if (client == nullptr) {
                return {};
            }
            return client->GetAuthorName();
        }

        /// @p knownName is that of the group's owner, when the asker kept it; empty falls back to the author the history recorded
        String OwnerOf(const SceneEditHistory::OpenGroup& group, const String& knownName) {
            if (!knownName.empty()) {
                return knownName;
            }
            if (group.owner == 0) {
                return String("the editor");
            }
            return group.author.empty() ? Format("client {}", group.owner) : group.author;
        }

        String OwnerNameOf(const GroupSource& source, const SceneEditHistory::OpenGroup& group) {
            return group.owner == source.ownerId ? source.ownerName : String();
        }

        /// The open group when it is the active scene's: a group of another scene is stale, and the next write of the history drops it
        const SceneEditHistory::OpenGroup* FindLiveGroup(const SceneEditHistory& history, Scene* scene) {
            const SceneEditHistory::OpenGroup* const group = history.GetOpenGroup();
            if (group == nullptr || scene == nullptr || !history.IsBoundTo(*scene)) {
                return nullptr;
            }
            return group;
        }

        ControlError EditOpen(const SceneEditHistory::OpenGroup& group, const String& ownerName, StringView why) {
            // The label and the name are client text: arguments, never the format
            return MakeControlError(SceneControlErrors::kEditOpen, Format("the edit group '{}' of {} is open: {}", group.label, OwnerOf(group, ownerName), why));
        }

        ControlError EditOpen(const GroupSource& source, const SceneEditHistory::OpenGroup& group, StringView why) {
            return EditOpen(group, OwnerNameOf(source, group), why);
        }

        /// Whether the `document` param of @p call names a document of @p kind; a missing or mistyped param names none (the handler says `invalid_params`)
        bool NamesDocumentOf(const ControlCall& call, EditorDocumentKind kind) {
            const Optional<String> id = GetParamString(call.Params(), "document");
            return id && DocumentIdName(kind, *id);
        }

        SceneGroupRule RuleOf(const ControlCall& call) {
            const StringView method = call.GetMethod();
            if (Contains(kWriteMethods, method)) {
                return SceneGroupRule::Others;
            }
            if (Contains(kNeverInGroup, method)) {
                return SceneGroupRule::Never;
            }
            if (method == "doc_set" || method == "doc_put" || method == "doc_list_insert" || method == "doc_list_remove") {
                return NamesDocumentOf(call, EditorDocumentKind::Scene) ? SceneGroupRule::Others : SceneGroupRule::Nothing;
            }
            if (method == "doc_save") {
                const bool readByScenes =
                    NamesDocumentOf(call, EditorDocumentKind::Scene) || NamesDocumentOf(call, EditorDocumentKind::NodeFile) || NamesDocumentOf(call, EditorDocumentKind::UIDocument);
                return readByScenes ? SceneGroupRule::Never : SceneGroupRule::Nothing;
            }
            if (method == "undo" || method == "redo") {
                // A `document` that is no string reads as none: the handler would answer invalid_params, but the gate cannot tell which history was
                // meant and holds the call back with the scene's
                const Optional<String> id = GetParamString(call.Params(), "document");
                return !id || DocumentIdName(EditorDocumentKind::Scene, *id) ? SceneGroupRule::Never : SceneGroupRule::Nothing;
            }
            return SceneGroupRule::Nothing;
        }

        /// The refusal of @p rule for a call of @p client, @p group being open and live
        Optional<ControlError> Refuse(const SceneEditHistory::OpenGroup& group, const ControlClient* client, SceneGroupRule rule, const String& ownerName) {
            if (rule == SceneGroupRule::Never) {
                return EditOpen(group, ownerName, "commit or roll it back first");
            }
            if (rule == SceneGroupRule::Nothing || group.owner == IdOf(client)) {
                return std::nullopt;
            }
            return EditOpen(group, ownerName, "wait until it ends");
        }

        Optional<ControlError> AskGate(GroupSource& source, const ControlCall& call) {
            if (source.history.GetOpenGroup() == nullptr) {
                return std::nullopt;
            }
            const SceneGroupRule rule = RuleOf(call);
            if (rule == SceneGroupRule::Nothing) {
                return std::nullopt;
            }
            const SceneEditHistory::OpenGroup* const group = FindLiveGroup(source.history, source.find());
            if (group == nullptr) {
                return std::nullopt;
            }
            return Refuse(*group, call.GetClient(), rule, OwnerNameOf(source, *group));
        }

        /// The state of the history after the call
        template <typename Answer>
        void FillState(Answer& answer, const SceneEditHistory& history, Scene& scene) {
            const CommandHistory& steps = history.GetSteps();
            answer.canRedo = steps.CanRedo();
            answer.canUndo = steps.CanUndo();
            answer.count = steps.GetStepCount();
            answer.dirty = history.IsDirty(scene);
            answer.position = steps.GetPosition();
        }

        std::expected<String, ControlError> ReadLabel(JsonView params) {
            auto label = RequireParamString(params, "label");
            if (!label) {
                return std::unexpected(label.error());
            }
            if (label->empty() || label->size() > SceneControlLimits::kMaxEditLabelBytes || HasControlCharacter(*label)) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'label' has to be 1 to {} bytes with no control character", SceneControlLimits::kMaxEditLabelBytes)));
            }
            return std::move(*label);
        }

        ControlError NoEdit() {
            return MakeControlError(SceneControlErrors::kNoEdit,
                                    "no edit group of the active scene is open (it may have ended with a Play, or been dropped when another scene became active or a node file replaced its objects)");
        }

        void HandleBegin(ControlCall& call, GroupSource& source) {
            // A held request can run after its connection's end hook, which does not run again: the group would have no owner to end it
            const ControlClient* const client = call.GetClient();
            if (client != nullptr && !client->IsLocal() && !client->IsConnected()) {
                call.Fail(ControlErrors::kNoClient, "the connection of this client has closed");
                return;
            }
            auto label = ReadLabel(call.Params());
            if (!label) {
                call.Fail(label.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            if (const SceneEditHistory::OpenGroup* const open = FindLiveGroup(source.history, *scene)) {
                call.Fail(EditOpen(source, *open, open->owner == IdOf(call.GetClient()) ? "this client opened it already" : "wait until it ends"));
                return;
            }
            source.ownerId = IdOf(call.GetClient());
            source.ownerName = NameOf(call.GetClient());
            source.history.BeginGroup(**scene, *label, source.ownerId);

            const SceneEditHistory::OpenGroup* const group = source.history.GetOpenGroup();
            SceneEditBeginAnswer answer;
            answer.author = TextView(StringView(group->author));
            answer.label = TextView(StringView(group->label));
            answer.scene = TextView((*scene)->GetName().ToStringView());
            call.ReplyObject(answer);
        }

        void HandleCommit(ControlCall& call, GroupSource& source) {
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const SceneEditHistory::OpenGroup* const group = source.history.GetOpenGroup();
            if (group == nullptr || !source.history.IsBoundTo(**scene)) {
                call.Fail(NoEdit());
                return;
            }
            if (group->owner != IdOf(call.GetClient())) {
                call.Fail(EditOpen(source, *group, "only its owner commits it"));
                return;
            }
            const String label = group->label;
            SceneEditCommitAnswer answer;
            answer.recorded = source.history.EndGroup();
            answer.label = TextView(StringView(label));
            answer.scene = TextView((*scene)->GetName().ToStringView());
            FillState(answer, source.history, **scene);
            call.ReplyObject(answer);
        }

        void HandleRollback(ControlCall& call, GroupSource& source) {
            bool force = false;
            if (FindGivenParam(call.Params(), "force")) {
                const Optional<bool> given = GetParamBool(call.Params(), "force");
                if (!given) {
                    call.Fail(ControlErrors::kInvalidParams, "'force' has to be a boolean");
                    return;
                }
                force = *given;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const SceneEditHistory::OpenGroup* const group = source.history.GetOpenGroup();
            if (group == nullptr || !source.history.IsBoundTo(**scene)) {
                call.Fail(NoEdit());
                return;
            }
            if (group->owner != IdOf(call.GetClient()) && !force) {
                call.Fail(EditOpen(source, *group, "only its owner rolls it back, or `force` takes an abandoned one over"));
                return;
            }
            const String label = group->label;
            const EditResult result = source.history.RollbackGroup(**scene);
            SceneEditRollbackAnswer answer;
            answer.dropped = result == EditResult::StepDropped;
            answer.label = TextView(StringView(label));
            answer.restored = result != EditResult::NothingToDo;
            answer.scene = TextView((*scene)->GetName().ToStringView());
            FillState(answer, source.history, **scene);
            call.ReplyObject(answer);
        }

        /// A connection that ended inside its group takes the edits back: nobody is left to commit or roll them back, and every other client is locked out meanwhile.
        /// A group of a scene that is no longer the active one cannot be rolled back (its commands may name what is gone), so it is dropped.
        void RollBackClientGroup(GroupSource& source, const ControlClient& client) {
            const SceneEditHistory::OpenGroup* const group = source.history.GetOpenGroup();
            if (group == nullptr || group->owner != client.GetId()) {
                return;
            }
            const size_t edits = group->GetEditCount();
            Scene* const scene = source.find();
            if (scene != nullptr && source.history.IsBoundTo(*scene)) {
                source.history.RollbackGroup(*scene);
            } else {
                source.history.DiscardGroup();
            }
            if (edits > 0) {
                // The name is client text: an argument, never the format
                LOG_WARNING("The control client '{}' (id {}) ended inside its edit group of {} edits, which is closed", client.GetName(), client.GetId(), edits);
            }
        }

    }  // namespace

    Optional<ControlError> RefuseInOpenGroup(const SceneEditHistory& history, Scene* activeScene, const ControlCall& call, SceneGroupRule rule) {
        const SceneEditHistory::OpenGroup* const group = FindLiveGroup(history, activeScene);
        if (group == nullptr) {
            return std::nullopt;
        }
        return Refuse(*group, call.GetClient(), rule, String());
    }

    void RegisterSceneGroupControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history) {
        const IntrusivePtr<GroupSource> source = New<GroupSource>(std::move(activeScene), history);
        service.SetCallGate("scene_group", [source](const ControlCall& call) { return AskGate(*source, call); });
        service.SetClientEndHook("scene_group", [source](ControlClient& client) { RollBackClientGroup(*source, client); });
        service.RegisterHandler("edit_begin", [source](ControlCall& call) { HandleBegin(call, *source); });
        service.RegisterHandler("edit_commit", [source](ControlCall& call) { HandleCommit(call, *source); });
        service.RegisterHandler("edit_rollback", [source](ControlCall& call) { HandleRollback(call, *source); });

        service.DescribeMethod("edit_begin", {"Opens an edit group of the active scene: the writes of this client until edit_commit are one undo step, which edit_rollback can take back. "
                                              "Other clients' writes are refused meanwhile, and undo, redo, the saves, files_apply and asset_delete of everyone",
                                              {{"label", "string", true, Format("What the step is called in history, 1 to {} bytes", SceneControlLimits::kMaxEditLabelBytes)}}});
        service.DescribeMethod("edit_commit", {"Ends the group of this client as one step of the edit history; a group with no edit leaves no step (recorded false)", {}});
        service.DescribeMethod("edit_rollback", {"Takes the edits of the open group back and drops it, leaving no step. Another client's group needs force, for one that its client abandoned",
                                                 {{"force", "boolean", false, "Roll back a group of another client"}}});
    }

}  // namespace BECore
