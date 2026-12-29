#include "SceneControlPut.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/SceneEditCommands.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlPutPlan.h>
#include <BECore/Scene/SceneControlSnapshot.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>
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

        /// The moves of PutWriter::Place() that give a node another parent
        Vector<PlannedMove> MovesOf(const ScenePutPlan& plan) {
            struct Anchor {
                SceneNode* parent = nullptr;
                size_t at = 0;
            };
            HashMap<const SceneNode*, Anchor> standIns;  // of the new nodes: where in the scene each comes to stand
            Vector<PlannedMove> moves;
            // A list stands behind the one that holds its parent, so the stand-in of a new parent is known by then
            for (const ChildListPut& list : plan.childLists) {
                const auto found = standIns.find(list.parent.Get());
                const Anchor anchor = found != standIns.end() ? found->second : Anchor{list.parent.Get(), 0};
                size_t at = anchor.at;
                for (const PlacedNode& placed : list.children) {
                    if (placed.isNew) {
                        standIns.insert({placed.node.Get(), Anchor{anchor.parent, at}});
                        continue;
                    }
                    if (placed.node->GetParent() != list.parent.Get()) {
                        moves.push_back({placed.node.Get(), anchor.parent, at});
                    }
                    ++at;
                }
            }
            return moves;
        }

        /// Whether the put takes @p reference out, or writes something else in its field, which is then the client's to say
        bool IsDroppedByPut(const ScenePutPlan& plan, const FollowedReference& reference) {
            const auto leaves = [&plan](const SceneNode* node) {
                // What was made at run time goes with the node it is below
                while (node->IsGeneratedInTree()) {
                    node = node->GetParent();
                }
                return eastl::any_of(plan.leaving.begin(), plan.leaving.end(), [node](const IntrusivePtr<SceneNode>& gone) { return gone.Get() == node; });
            };
            if (leaves(reference.holder) || leaves(reference.target)) {
                return true;
            }
            for (const ComponentListPut& list : plan.componentLists) {
                if (eastl::find(list.removed.begin(), list.removed.end(), reference.component) != list.removed.end()) {
                    return true;
                }
            }
            for (const ComponentPut& put : plan.components) {
                const bool writesField = put.component == reference.component.Get() && eastl::any_of(put.edit.fields.begin(), put.edit.fields.end(), [&reference](const EditedField& change) {
                                             return !change.element && change.field->name == reference.GetReflectedField();
                                         });
                if (writesField) {
                    // The fields a script declares are presented only once it is initialized
                    put.wanted->Initialize();
                    return !HoldsReference(*put.wanted, reference);
                }
            }
            return false;
        }

        /// What a put writes, and the references it writes anew so that they stay on their nodes through its moves
        struct CheckedPut {
            ScenePutPlan plan;
            Vector<FollowedReference> followed;
        };

        std::expected<CheckedPut, ControlError> PlanWithMoves(Scene& scene, SceneNode& target, bool isRoot, JsonView live, JsonView given, PoolNameMode names) {
            auto plan = PlanScenePut(target, isRoot, live, given, names);
            if (!plan) {
                return std::unexpected(std::move(plan.error()));
            }
            CheckedPut put{std::move(*plan), {}};
            if (const Vector<PlannedMove> moves = MovesOf(put.plan); !moves.empty()) {
                const auto nodeFiles = [](StringView path, pugi::xml_document& out, String& error) { return CoreManager::GetNodeFileImages().MakeLoader()(path, out, error); };
                const auto isDropped = [&put](const FollowedReference& reference) { return IsDroppedByPut(put.plan, reference); };
                auto followed = CollectReferencesBrokenByMoves(scene, {moves.data(), moves.size()}, nodeFiles, isDropped);
                if (!followed) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("the put cannot move its nodes: {}", followed.error())));
                }
                put.followed = std::move(*followed);
            }
            return put;
        }

        /// The plan of the put of @p given into @p target; changes nothing, and interns only while @p authoring a put that nothing else refuses
        std::expected<CheckedPut, ControlError> Plan(Scene& scene, SceneNode& target, bool isRoot, JsonView given, bool authoring) {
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
                return PlanWithMoves(scene, target, isRoot, JsonView(live, 0), given, PoolNameMode::KnownOnly);
            }
            // The pool never frees, so everything else is checked before the load that fills it
            if (auto checked = PlanWithMoves(scene, target, isRoot, JsonView(live, 0), given, PoolNameMode::SkipUnknown); !checked) {
                return checked;
            }
            return PlanWithMoves(scene, target, isRoot, JsonView(live, 0), given, PoolNameMode::Intern);
        }

        /// A field of a component that was written, or a component that was added or removed, for the touch record
        struct ComponentTouch {
            uint64_t node = 0;
            IntrusivePtr<IComponent> component;  // its place among its class is known once the whole plan is written
            StringView field;
        };

        /// What a write of a plan did. A part that did not go in leaves the rest written, so a write that is not complete may still have changed
        struct PutResult {
            bool changed = false;
            bool complete = true;
        };

        /// A node the answer names as removed
        struct RemovedNode {
            uint64_t id = 0;
            String path;
            SmallVector<StringView, 8> components;  // class names (static storage)
        };

        /// A component the answer names as taken off a node that stays
        struct RemovedComponent {
            uint64_t id = 0;
            String path;
            StringView type;  // static storage
        };

        /// What a plan takes out, as the answer says it
        struct PutRemovals {
            Vector<RemovedNode> nodes;
            Vector<RemovedComponent> components;
        };

        /// Read ahead of the write, after which a path is another or none
        PutRemovals ReadRemovals(const ScenePutPlan& plan) {
            PutRemovals removals;
            removals.nodes.reserve(plan.leaving.size());
            for (const IntrusivePtr<SceneNode>& node : plan.leaving) {
                RemovedNode& removed = removals.nodes.emplace_back();
                removed.id = node->GetRuntimeId();
                AppendSceneNodePath(removed.path, *node);
                for (const auto& component : node->GetComponents()) {
                    removed.components.push_back(component->GetTypeMeta().typeName);
                }
            }
            for (const ComponentListPut& list : plan.componentLists) {
                for (const IntrusivePtr<IComponent>& component : list.removed) {
                    RemovedComponent& removed = removals.components.emplace_back();
                    removed.id = list.node->GetRuntimeId();
                    AppendSceneNodePath(removed.path, *list.node);
                    removed.type = component->GetTypeMeta().typeName;
                }
            }
            return removals;
        }

        void WriteRemovals(JsonWriter& answer, const PutRemovals& removals) {
            answer.Key("removed");
            answer.BeginArray();
            for (const RemovedNode& node : removals.nodes) {
                answer.BeginObject();
                answer.Key("components");
                answer.BeginArray();
                for (const StringView type : node.components) {
                    answer.Value(type);
                }
                answer.EndArray();
                answer.Member("id", node.id);
                answer.Member("path", StringView(node.path));
                answer.EndObject();
            }
            answer.EndArray();
            answer.Key("removedComponents");
            answer.BeginArray();
            for (const RemovedComponent& component : removals.components) {
                answer.BeginObject();
                answer.Member("id", component.id);
                answer.Member("path", StringView(component.path));
                answer.Member("type", component.type);
                answer.EndObject();
            }
            answer.EndArray();
        }

        /// Writes a plan into a scene as edits of its history, and notes what the touch record is told
        class PutWriter {
        public:
            PutWriter(Scene& scene, SceneEditHistory& history) : _scene(scene), _history(history) {}

            /// Writes @p plan as one step labelled @p label, and @p followed anew once the nodes are at their places
            PutResult Write(ScenePutPlan& plan, const Vector<FollowedReference>& followed, StringView label) {
                if (plan.IsEmpty()) {
                    return {};
                }
                _history.BeginGroup(_scene, String(label));
                // The new nodes go in one at a time and may name each other
                const Scene::ReferenceCheckHold hold(_scene);
                WriteNodeValues(plan.nodes);
                // Ahead of what shifts the places of the components, and of the elements of a canvas, which the edits name them by
                WriteFields(plan.components, label);
                for (const ComponentPut& put : plan.components) {
                    ChangeElements(put);
                }
                for (ComponentListPut& list : plan.componentLists) {
                    ChangeComponents(list);
                }
                // Everything is placed ahead of the removals, which take what is left with all that is still below it
                for (ChildListPut& list : plan.childLists) {
                    Place(list);
                }
                for (const IntrusivePtr<SceneNode>& node : plan.removed) {
                    NoteNode(node->GetRuntimeId());
                    Check(_history.RemoveNode(_scene, *node));
                }
                Check(RewriteReferences(_history, _scene, followed));
                const bool changed = _history.EndGroup();
                return {changed, _complete};
            }

            void Report(ControlService& service) const {
                for (const uint64_t node : _nodes) {
                    service.ReportTouch(node);
                }
                for (const ComponentTouch& touch : _components) {
                    const SceneNode* const node = touch.component->TryGetNode();
                    const uint32_t ordinal = node != nullptr ? ComponentOrdinalOf(*node, *touch.component) : 0;
                    service.ReportTouch(touch.node, touch.component->GetTypeMeta().typeName, touch.field, ordinal);
                }
            }

        private:
            void Check(bool done) {
                _complete = done && _complete;
            }

            void NoteNode(uint64_t node) {
                if (_noted.insert(node).second) {
                    _nodes.push_back(node);
                }
            }

            void WriteNodeValues(const Vector<NodePut>& nodes) {
                for (const NodePut& put : nodes) {
                    NoteNode(put.node->GetRuntimeId());
                    if (put.name) {
                        Check(_history.RenameNode(_scene, *put.node, *put.name));
                    }
                    if (put.layer) {
                        Check(_history.SetNodeLayer(_scene, *put.node, *put.layer));
                    }
                }
            }

            /// A canvas is touched at `elements` once, whatever was written or replaced in its tree
            void NoteWritten(const ComponentPut& put) {
                const uint64_t node = put.component->GetNode().GetRuntimeId();
                const IntrusivePtr<IComponent> component(put.component);
                bool wroteElements = !put.lists.empty();
                for (const EditedField& change : put.edit.fields) {
                    if (change.element) {
                        wroteElements = true;
                    } else {
                        _components.push_back({node, component, change.field->name});
                    }
                }
                if (wroteElements) {
                    _components.push_back({node, component, kElementsField});
                }
            }

            void WriteFields(Vector<ComponentPut>& puts, StringView label) {
                SmallVector<IComponent*, 16> components;
                for (const ComponentPut& put : puts) {
                    NoteWritten(put);
                    if (!put.edit.fields.empty()) {
                        components.push_back(put.component);
                    }
                }
                if (components.empty()) {
                    return;
                }
                SceneEditCapture capture;
                _history.BeginEdit(_scene, capture, {components.data(), components.size()});
                for (ComponentPut& put : puts) {
                    if (put.edit.fields.empty()) {
                        continue;
                    }
                    const ComponentEditCommand command(AddressOf(*put.component), eastl::move(put.edit));
                    Check(command.Apply(*put.component, EditSide::After));
                }
                _history.CommitEdit(_scene, capture, label);
            }

            void ChangeElements(const ComponentPut& put) {
                for (const ElementListPut& list : put.lists) {
                    for (const size_t at : list.removed) {
                        Check(_history.RemoveListElement(_scene, *put.component, list.path, at).has_value());
                    }
                    size_t at = list.at;
                    for (const JsonView entry : list.inserted) {
                        JsonDeserializer reader;
                        reader.SetDegreeTurns(true);
                        reader.Load(entry);
                        Check(_history.InsertLoadedListElement(_scene, *put.component, list.path, at++, reader).has_value());
                    }
                }
            }

            void ChangeComponents(ComponentListPut& list) {
                const uint64_t node = list.node->GetRuntimeId();
                for (const IntrusivePtr<IComponent>& component : list.removed) {
                    _components.push_back({node, component, {}});
                    Check(_history.RemoveComponent(_scene, *list.node, *component));
                }
                for (AddedComponent& added : list.added) {
                    _components.push_back({node, added.component, {}});
                    added.component->Initialize();
                    Check(_history.InsertComponent(_scene, *list.node, eastl::move(added.component), added.at));
                }
            }

            /// Gives the parent of @p list its authored children in their order; a node that is already in turn is not moved
            void Place(ChildListPut& list) {
                SceneNode& parent = *list.parent;
                HashSet<const SceneNode*> listed;
                for (const PlacedNode& placed : list.children) {
                    listed.insert(placed.node.Get());
                }
                // Ahead of `at` stand the children that are placed and those that are not of the list: generated ones and those that are to leave
                size_t at = 0;
                for (PlacedNode& placed : list.children) {
                    const auto& siblings = parent.GetChildren();
                    size_t next = at;
                    while (next < siblings.size() && listed.find(siblings[next].Get()) == listed.end()) {
                        ++next;
                    }
                    if (placed.isNew) {
                        NoteNode(placed.node->GetRuntimeId());
                        Check(InsertNewNode(_scene, _history, placed, parent, at));
                    } else if (next < siblings.size() && siblings[next] == placed.node) {
                        at = next;
                    } else {
                        NoteNode(placed.node->GetRuntimeId());
                        Check(_history.MoveNode(_scene, *placed.node, &parent, at));
                    }
                    ++at;
                }
            }

            Scene& _scene;
            SceneEditHistory& _history;
            Vector<uint64_t> _nodes;  // those whose name, layer or place changed, and those that came or went, each once
            HashSet<uint64_t> _noted;
            Vector<ComponentTouch> _components;
            bool _complete = true;
        };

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
            auto put = Plan(**scene, *target, isRoot, *snapshot, source.authoring && source.authoring());
            if (!put) {
                call.Fail(put.error());
                return;
            }
            ScenePutPlan& plan = put->plan;
            const PutRemovals removals = ReadRemovals(plan);
            PutWriter writer(**scene, source.history);
            const String label = isRoot ? String("Put the scene") : Format("Put {}", target->GetName().ToStringView());
            const PutResult written = writer.Write(plan, put->followed, label);
            // Ahead of the failure too: what went in stays, and the editor and the journal have to hear of it
            if (written.changed) {
                writer.Report(service);
                SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            }
            if (!written.complete) {
                call.Fail(ControlErrors::kInternalError, "a part of the snapshot was not written; scene_snapshot shows what holds now");
                return;
            }
            String path;
            if (!isRoot) {
                AppendSceneNodePath(path, *target);
            }
            const uint64_t id = isRoot ? 0 : target->GetRuntimeId();
            call.Reply([&](JsonWriter& answer) {
                answer.BeginObject();
                answer.Key("added");
                answer.BeginArray();
                for (const uint64_t added : plan.added) {
                    answer.Value(added);
                }
                answer.EndArray();
                answer.Member("changed", written.changed);
                answer.Member("id", id);
                answer.Member("node", StringView(path));
                WriteRemovals(answer, removals);
                answer.Member("scene", (*scene)->GetName());
                answer.EndObject();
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
