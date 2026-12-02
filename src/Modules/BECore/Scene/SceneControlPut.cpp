#include "SceneControlPut.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/SceneEditCommands.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlPutPlan.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Events/SceneEvents.h>

namespace BECore {

    namespace {

        constexpr StringView kSnapshotParam = "snapshot";
        constexpr StringView kElementsField = "elements";

        /// What the handler of one registration holds
        struct PutSource : RefCounted {
            PutSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory& edits) : find(std::move(provider)), authoring(std::move(authoringProvider)), history(edits) {}

            SceneProvider find;
            SceneAuthoringProvider authoring;
            SceneEditHistory& history;
        };

        /// The plan of the put of @p given into @p target; changes nothing, and interns only while @p authoring a put that nothing else refuses
        std::expected<ScenePutPlan, ControlError> Plan(SceneNode& target, bool isRoot, JsonView given, bool authoring) {
            String text;
            JsonWriter writer(text);
            const auto written = isRoot ? WriteSceneRootSnapshot(writer, target) : WriteSceneNodeSnapshot(writer, target);
            if (!written) {
                return std::unexpected(written.error());
            }
            JsonTape live;
            if (!live.Parse(text).has_value()) {
                return std::unexpected(MakeControlError(ControlErrors::kInternalError, "the snapshot of the node cannot be read back"));
            }
            if (!authoring) {
                return PlanScenePut(target, isRoot, JsonView(live, 0), given, PoolNameMode::KnownOnly);
            }
            // The pool never frees, so everything else is checked before the load that fills it
            if (auto checked = PlanScenePut(target, isRoot, JsonView(live, 0), given, PoolNameMode::SkipUnknown); !checked) {
                return checked;
            }
            return PlanScenePut(target, isRoot, JsonView(live, 0), given, PoolNameMode::Intern);
        }

        /// A field of a component that was written, for the touch record
        struct WrittenField {
            const IComponent* component = nullptr;
            StringView field;
        };

        /// Writes @p plan as one step of @p history; whether anything changed
        std::expected<bool, ControlError> Apply(Scene& scene, SceneEditHistory& history, ScenePutPlan& plan, StringView label, Vector<WrittenField>& written) {
            if (plan.IsEmpty()) {
                return false;
            }
            history.BeginGroup(scene, String(label));
            for (const NodePut& put : plan.nodes) {
                if (put.name) {
                    history.RenameNode(scene, *put.node, *put.name);
                }
                if (put.layer) {
                    history.SetNodeLayer(scene, *put.node, *put.layer);
                }
            }
            bool applied = true;
            if (!plan.components.empty()) {
                SmallVector<IComponent*, 16> components;
                for (const ComponentPut& put : plan.components) {
                    components.push_back(put.component);
                }
                SceneEditCapture capture;
                history.BeginEdit(scene, capture, {components.data(), components.size()});
                for (ComponentPut& put : plan.components) {
                    bool wroteElements = false;
                    for (const EditedField& change : put.edit.fields) {
                        if (!change.element) {
                            written.push_back({put.component, change.field->name});
                        } else if (!wroteElements) {
                            written.push_back({put.component, kElementsField});
                            wroteElements = true;
                        }
                    }
                    const ComponentEditCommand command(AddressOf(*put.component), eastl::move(put.edit));
                    applied = command.Apply(*put.component, EditSide::After) && applied;
                }
                history.CommitEdit(scene, capture, label);
            }
            const bool changed = history.EndGroup();
            if (!applied) {
                return std::unexpected(MakeControlError(ControlErrors::kInternalError, "a value of the snapshot was not written; scene_snapshot shows what holds now"));
            }
            return changed;
        }

        void HandleScenePut(ControlCall& call, ControlService& service, PutSource& source) {
            const Optional<JsonView> node = FindParam(call.Params(), "node");
            Optional<SceneNodeRef> ref;
            if (!node || !node->IsNull()) {
                auto read = RequireParamNode(call.Params());
                if (!read) {
                    call.Fail(read.error());
                    return;
                }
                ref = std::move(*read);
            }
            const Optional<JsonView> snapshot = FindParam(call.Params(), kSnapshotParam);
            if (!snapshot || !snapshot->IsObject()) {
                call.Fail(ControlErrors::kInvalidParams, Format("'{}' has to be an object, as scene_snapshot answers one", kSnapshotParam));
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const bool isRoot = !ref;
            SceneNode* target = &(*scene)->GetRootNode();
            if (ref) {
                const auto named = RequireSceneNode(**scene, std::move(*ref));
                if (!named) {
                    call.Fail(named.error());
                    return;
                }
                if (const auto authored = RequireAuthoredNode(*named); !authored) {
                    call.Fail(authored.error());
                    return;
                }
                target = named->node;
            }
            auto plan = Plan(*target, isRoot, *snapshot, source.authoring && source.authoring());
            if (!plan) {
                call.Fail(plan.error());
                return;
            }
            Vector<WrittenField> written;
            const String label = isRoot ? String("Put the scene") : Format("Put {}", target->GetName().ToStringView());
            const auto changed = Apply(**scene, source.history, *plan, label, written);
            if (!changed) {
                call.Fail(changed.error());
                return;
            }
            if (*changed) {
                for (const NodePut& put : plan->nodes) {
                    ReportNodeTouched(service, *put.node);
                }
                for (const WrittenField& field : written) {
                    ReportNodeTouched(service, field.component->GetNode(), field.component->GetTypeMeta().typeName, field.field);
                }
                SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            }
            String path;
            if (!isRoot) {
                AppendSceneNodePath(path, *target);
            }
            const uint64_t id = isRoot ? 0 : target->GetRuntimeId();
            call.Reply([&](JsonWriter& writer) {
                writer.BeginObject();
                writer.Key("added");
                writer.BeginArray();
                writer.EndArray();
                writer.Member("changed", *changed);
                writer.Member("id", id);
                writer.Member("node", StringView(path));
                writer.Member("scene", (*scene)->GetName());
                writer.EndObject();
            });
        }

    }  // namespace

    void RegisterScenePutControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history) {
        const IntrusivePtr<PutSource> source = New<PutSource>(std::move(activeScene), std::move(authoring), history);
        service.RegisterHandler("scene_put", [&service, source](ControlCall& call) { HandleScenePut(call, service, *source); });
        service.DescribeMethod("scene_put", {"Makes a node of the active scene, or the whole scene, match a snapshot, as one undoable edit; all of it or nothing",
                                             {{"node", "any", true, "The path (a string) or the id (an integer) of the node, or null for the scene from its root"},
                                              {"snapshot", "object", true, "An entry as scene_snapshot answers it; a member of a node it leaves out stays as it is"}}});
    }

}  // namespace BECore
