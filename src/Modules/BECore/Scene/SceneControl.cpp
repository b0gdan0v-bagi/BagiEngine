#include "SceneControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlAnswers.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlSetPlan.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <BECore/Scene/SceneReferences.h>
#include <BECore/Scene/SceneTreeListing.h>
#include <Events/SceneEvents.h>

namespace BECore {

    namespace {

        /// What the handlers of one registration share
        struct SceneSource : RefCounted {
            SceneSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory* editHistory)
                : find(std::move(provider)), authoring(std::move(authoringProvider)), history(editHistory) {}

            /// The history the registration was given, else the one of CoreManager, asked at each call
            [[nodiscard]] SceneEditHistory& GetHistory() const {
                return history != nullptr ? *history : CoreManager::GetSceneEditHistory();
            }

            SceneProvider find;
            SceneAuthoringProvider authoring;
            SceneEditHistory* history = nullptr;
        };

        /// `{component, id, node, path, value}`. By hand: `value` is a `PropertyValue`, written as the bare scalar
        void WriteFieldAnswer(JsonWriter& writer, StringView component, const NamedSceneNode& node, StringView path, const SceneReadValue& read) {
            writer.BeginObject();
            writer.Member("component", component);
            writer.Member("id", node.id);
            writer.Member("node", StringView(node.path));
            writer.Member("path", path);
            writer.Key("value");
            if (read.members.empty()) {
                WritePropertyValue(writer, read.value);
            } else {
                writer.BeginObject();
                for (const SceneReadValue::Member& member : read.members) {
                    writer.Key(member.name);
                    WritePropertyValue(writer, member.value);
                }
                writer.EndObject();
            }
            writer.EndObject();
        }

        void HandleSceneTree(ControlCall& call, SceneSource& source) {
            const auto limit = ReadParamCount(call.Params(), "limit", SceneControlLimits::kDefaultTreeNodes, 1, SceneControlLimits::kMaxTreeNodes);
            if (!limit) {
                call.Fail(limit.error());
                return;
            }
            Optional<SceneNodeRef> startRef;
            if (FindParam(call.Params(), "node")) {
                auto ref = RequireParamNode(call.Params());
                if (!ref) {
                    call.Fail(ref.error());
                    return;
                }
                startRef = std::move(*ref);
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            SceneTreeAnswer answer;
            answer.scene = TextView((*scene)->GetName().ToStringView());
            if (const Vec3d& origin = (*scene)->GetOrigin(); origin != Vec3d{}) {
                answer.origin = origin;
            }
            if (const Vec2 view = (*scene)->GetDefaultViewSize(); view.x > 0.0f && view.y > 0.0f) {
                SceneViewSizeAnswer& size = answer.view.emplace();
                size.width = view.x;
                size.height = view.y;
            }
            SceneTreeListing listing(answer, *limit);
            if (startRef) {
                const auto start = RequireSceneNode(**scene, std::move(*startRef));
                if (!start) {
                    call.Fail(start.error());
                    return;
                }
                listing.AddFrom(*start->node);
            } else {
                listing.AddChildren((*scene)->GetRootNode(), 0, false);
            }
            call.ReplyObject(answer);
        }

        void HandleSceneGet(ControlCall& call, SceneSource& source) {
            const auto request = ReadComponentRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            Optional<String> path;
            if (FindParam(call.Params(), "path")) {
                auto text = RequireParamString(call.Params(), "path");
                if (!text) {
                    call.Fail(text.error());
                    return;
                }
                path = std::move(*text);
            }
            const auto target = RequireComponent(source.find, *request);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            if (!path) {
                call.Reply([&](JsonWriter& writer) {
                    writer.BeginObject();
                    writer.Member("component", StringView(request->component));
                    writer.Key("fields");
                    target->component->WriteJson(writer);
                    writer.Member("id", target->node.id);
                    target->component->WriteLiveMember(writer);
                    writer.Member("node", StringView(target->node.path));
                    writer.EndObject();
                });
                return;
            }
            const auto value = ReadSceneValue(*target->component, *path);
            if (!value) {
                call.Fail(MakePropertyControlError(value.error()));
                return;
            }
            call.Reply([&](JsonWriter& writer) { WriteFieldAnswer(writer, request->component, target->node, *path, *value); });
        }

        std::unexpected<ControlError> RefuseReference(const SceneSetPlan& plan, PropertyErrorCode code, StringView reason) {
            return std::unexpected(MakePropertyControlError({code, Format("path '{}': {}", plan.path, reason)}));
        }

        /**
         * @brief The node the value of a `scene_set` names for the reference of @p plan held on @p from: a reference text that resolves from there, a
         * node path, or a node id. Null for `""`, which names none
         */
        std::expected<SceneNode*, ControlError> FindReferenceTarget(const SceneSetPlan& plan, Scene& scene, const SceneNode& from) {
            const PropertyValue& value = plan.leaves.front().value;
            if (const String* const text = std::get_if<String>(&value)) {
                if (text->empty()) {
                    return nullptr;
                }
                // Ahead of the path, so that a reference text means what it meant before a node path was taken
                if (SceneNode* const node = FindReferencedNode(from, StringView(*text))) {
                    return node;
                }
                if (const auto named = RequireSceneNode(scene, SceneNodeRef{.path = *text})) {
                    return named->node;
                }
                return RefuseReference(plan, PropertyErrorCode::not_found, Format("no node has the path or the reference '{}'", ShownClientText(StringView(*text))));
            }
            uint64_t id = 0;
            if (const int64_t* const signedId = std::get_if<int64_t>(&value)) {
                if (*signedId < 0) {
                    return RefuseReference(plan, PropertyErrorCode::not_found, Format("no node of the scene has the id {}", *signedId));
                }
                id = static_cast<uint64_t>(*signedId);
            } else if (const uint64_t* const unsignedId = std::get_if<uint64_t>(&value)) {
                id = *unsignedId;
            } else {
                return RefuseReference(plan, PropertyErrorCode::type_mismatch, Format("a reference takes a node path, a node id or \"\"; got {}", PropertyValueKindName(value)));
            }
            if (id == scene.GetRootNode().GetRuntimeId()) {
                return RefuseReference(plan, PropertyErrorCode::not_found, "the scene root cannot be referenced");
            }
            // 0 is no node's id, and as a SceneNodeRef it would read the path
            if (id != 0) {
                if (const auto named = RequireSceneNode(scene, SceneNodeRef{.id = id})) {
                    return named->node;
                }
            }
            return RefuseReference(plan, PropertyErrorCode::not_found, Format("no node of the scene has the id {}", id));
        }

        /**
         * @brief The text a `scene_set` writes into the reference of @p plan held on @p from
         *
         * A node that lacks an id gets one, as part of the edit of @p capture when @p history has one open, with no step when @p history is null.
         */
        std::expected<String, ControlError> MakeReferenceValue(const SceneSetPlan& plan, Scene& scene, const SceneNode& from, SceneEditHistory* history, SceneEditCapture& capture) {
            const auto found = FindReferenceTarget(plan, scene, from);
            if (!found) {
                return std::unexpected(found.error());
            }
            SceneNode* const target = *found;
            if (target == nullptr) {
                return String();
            }
            NamedSceneNode named{target, target->GetRuntimeId(), {}};
            AppendSceneNodePath(named.path, *target);
            if (plan.reference.target == ReferenceTarget::Component && !target->GetComponent(plan.reference.typeName)) {
                return RefuseReference(plan, PropertyErrorCode::not_found, Format("the node '{}' has no {}", ShownClientText(StringView(named.path)), plan.reference.typeName));
            }
            const String* const given = std::get_if<String>(&plan.leaves.front().value);
            if (given != nullptr && FindReferencedNode(from, StringView(*given)) == target) {
                // Content, as at a load: only texts that resolve get here
                static_cast<void>(PoolString::Intern(StringView(*given)));
                return *given;
            }
            Optional<PoolString> text;
            if (history != nullptr) {
                if (const auto authored = RequireAuthoredNode(named); !authored) {
                    return std::unexpected(authored.error());
                }
                if (target->HasEditorFlag(EditorFlags::Locked)) {
                    return RefuseReference(plan, PropertyErrorCode::read_only, Format("the node '{}' is locked in the editor", ShownClientText(StringView(named.path))));
                }
                text = history->MakeReference(scene, capture, from, *target);
            } else {
                text = MakeReferenceText(from, *target);
            }
            if (!text) {
                return RefuseReference(
                    plan, PropertyErrorCode::not_found,
                    Format("no reference can name '{}' from here: a locked node on the way would need an id, or a nearer id shadows the way", ShownClientText(StringView(named.path))));
            }
            const StringView made = text->ToStringView();
            return String(made.data(), made.size());
        }

        void HandleSceneSet(ControlCall& call, ControlService& service, SceneSource& source) {
            const auto request = ReadComponentRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            const auto path = RequireParamString(call.Params(), "path");
            if (!path) {
                call.Fail(path.error());
                return;
            }
            const auto value = ReadPropertyValue(call.Params());
            if (!value) {
                call.Fail(value.error());
                return;
            }
            const auto target = RequireComponent(source.find, *request);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const bool authoring = source.authoring && source.authoring();
            // What a save leaves out is no edit of the scene: written with no step and no unsaved mark
            const bool authored = RequireAuthoredNode(target->node).has_value();
            SceneEditHistory& history = source.GetHistory();
            Scene& scene = *target->scene;
            IComponent& component = *target->component;
            auto plan = PlanSceneSet(component, *path, *value);
            if (!plan) {
                call.Fail(MakePropertyControlError(plan.error()));
                return;
            }
            const std::expected<PropertyValue, PropertyError> before = ReadSceneSet(component, *plan);
            SceneEditCapture capture;
            IComponent* const edited[] = {&component};
            if (authored) {
                history.BeginEdit(scene, capture, edited);
            }
            // After BeginEdit: an id the target takes is part of the step
            if (plan->shape == SceneSetShape::Reference) {
                auto text = MakeReferenceValue(*plan, scene, *target->node.node, authored ? &history : nullptr, capture);
                if (!text) {
                    call.Fail(text.error());
                    return;
                }
                plan->leaves.front().value = PropertyValue(std::in_place_type<String>, std::move(*text));
            }
            // A refusal leaves the whole value as it was. The leaves hold what the plan parsed, but a `range` can still refuse a later member of a vector,
            // so those written before it are put back
            Array<std::expected<PropertyValue, PropertyError>, SceneSetPlan::kMaxLeaves> replaced;
            for (size_t i = 0; i < plan->leaves.size(); ++i) {
                const SceneSetPlan::Leaf& leaf = plan->leaves[i];
                replaced[i] = GetProperty(TypedRef::Of(component), StringView(leaf.path));
                if (const auto written = WriteComponentField(component, leaf.path, leaf.value, authoring); !written) {
                    for (size_t back = 0; back < i; ++back) {
                        if (replaced[back]) {
                            static_cast<void>(WriteComponentField(component, plan->leaves[back].path, *replaced[back], authoring));
                        }
                    }
                    call.Fail(MakePropertyControlError(written.error()));
                    return;
                }
            }
            // A path starts with the name of a field of the component: what a write succeeded through
            const StringView field = StringView(plan->path).substr(0, StringView(plan->path).find_first_of(".["));
            component.OnPropertyWritten(field);
            const StringView type = component.GetTypeMeta().typeName;
            if (authored) {
                // No merge target: one write is one step, and no gesture joins it
                if (!history.CommitEdit(scene, capture, Format("Set {} of {}", field, type))) {
                    const std::expected<PropertyValue, PropertyError> after = ReadSceneSet(component, *plan);
                    if (!before || !after || *before != *after) {
                        history.MarkChangedOutside();  // a field the history cannot capture
                    }
                }
            }
            // The answer is what the field holds now, which the component may have changed
            auto readBack = ReadSceneSet(component, *plan);
            if (!readBack) {
                call.Fail(ControlErrors::kInternalError, Format("the value was written but cannot be read back: {}", readBack.error().message));
                return;
            }
            ReportNodeTouched(service, *target->node.node, type, field, ComponentOrdinalOf(*target->node.node, component));
            if (!authored) {
                SceneEvents::SceneNodeEditedEvent::Emit(target->scene, target->node.node);
            }
            const SceneReadValue held{.value = std::move(*readBack)};
            call.Reply([&](JsonWriter& writer) { WriteFieldAnswer(writer, request->component, target->node, plan->path, held); });
        }

    }  // namespace

    void RegisterSceneControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory* history) {
        const IntrusivePtr<SceneSource> source = New<SceneSource>(std::move(activeScene), std::move(authoring), history);
        service.RegisterHandler("scene_tree", [source](ControlCall& call) { HandleSceneTree(call, *source); });
        service.RegisterHandler("scene_get", [source](ControlCall& call) { HandleSceneGet(call, *source); });
        service.RegisterHandler("scene_set", [&service, source](ControlCall& call) { HandleSceneSet(call, service, *source); });

        const ControlParamInfo node{"node", "any", true,
                                    "The node: its path (a string: names below the scene root joined by '/', '[n]' for a later namesake) or its id (an integer, as scene_tree lists it)"};
        const ControlParamInfo component{"component", "string", true, "The type name of a component of the node"};
        const ControlParamInfo index{"index", "integer", false, "Which component of that type, from 0"};
        service.DescribeMethod("scene_tree", {"The nodes of the active scene with their paths, ids, layers and component types, and the size of its view",
                                              {{"node", "any", false, "The path (a string) or the id (an integer) of a node: only it and what is below it"},
                                               {"limit", "integer", false, Format("The most nodes to list, {} by default", SceneControlLimits::kDefaultTreeNodes)}},
                                              /*quiet=*/true});
        service.DescribeMethod("scene_get", {"The fields of a component of a node, or one of them by its path; `live` beside all fields is what a physics body has reached",
                                             {node, component, index, {"path", "string", false, "The field, as in get_property; all fields without it"}},
                                             /*quiet=*/true});
        service.DescribeMethod("scene_set", {"Writes a field of a component of a node, as an edit in the inspector does",
                                             {node,
                                              component,
                                              index,
                                              {"path", "string", true, "The field, as in set_property; an element of a canvas takes x, anchor, cornerRadius without style or box"},
                                              {"value", "any", true,
                                               "A boolean, a number or a string (a length, a colour or corner radii whole, as a UI file writes them; a rotation in degrees, about Z or \"x,y,z\"); "
                                               "a field that names a node or a component takes the node's path or its id (an integer), \"\" clears it; "
                                               "outside the editor run mode a name field takes only "
                                               "a text the program knows"}}});
    }

    void ReportNodeTouched(ControlService& service, const SceneNode& node, StringView component, StringView field, uint32_t index) {
        service.ReportTouch(node.GetRuntimeId(), component, field, index);
    }

    void ReportNodeTouched(const SceneNode& node, StringView component, StringView field, uint32_t index) {
        ReportNodeTouched(CoreManager::GetControlService(), node, component, field, index);
    }

}  // namespace BECore
