#include "SceneControlComponents.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlComponents.gen.hpp>

namespace BECore {

    namespace {

        /// What the handlers of one registration share
        struct ComponentsSource : RefCounted {
            ComponentsSource(SceneProvider provider, SceneEditHistory& edits) : find(std::move(provider)), history(edits) {}

            SceneProvider find;
            SceneEditHistory& history;
        };

        /// Announces the change, then reports the touch and answers. @p type is the registry's name, which outlives the component that stood at @p ordinal
        void FinishChange(ControlCall& call, ControlService& service, Scene& scene, const NamedSceneNode& named, StringView type, uint32_t ordinal) {
            SceneEvents::SceneStructureEditedEvent::Emit(&scene);
            ReportNodeTouched(service, *named.node, type, {}, ordinal);
            SceneComponentAnswer answer;
            answer.component = TextView(type);
            answer.id = named.id;
            answer.node = TextView(StringView(named.path));
            call.ReplyObject(answer);
        }

        /// Reports the touch and answers where @p component stands. A call that changed nothing is announced to no one
        void FinishPlace(ControlCall& call, ControlService& service, Scene& scene, const NamedSceneNode& named, const IComponent& component, bool changed) {
            const StringView type = component.GetTypeMeta().typeName;
            if (changed) {
                SceneEvents::SceneStructureEditedEvent::Emit(&scene);
            }
            const uint32_t ordinal = ComponentOrdinalOf(*named.node, component);
            ReportNodeTouched(service, *named.node, type, {}, ordinal);
            SceneComponentPlaceAnswer answer;
            answer.component = TextView(type);
            answer.id = named.id;
            answer.index = ordinal;
            answer.node = TextView(StringView(named.path));
            call.ReplyObject(answer);
        }

        void HandleSceneAddComponent(ControlCall& call, ControlService& service, ComponentsSource& source) {
            auto ref = RequireParamNode(call.Params());
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            const auto type = RequireParamString(call.Params(), "type");
            if (!type) {
                call.Fail(type.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto named = RequireSceneNode(**scene, std::move(*ref));
            if (!named) {
                call.Fail(named.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(*named); !authored) {
                call.Fail(authored.error());
                return;
            }
            const AbstractFactory<IComponent>& factory = AbstractFactory<IComponent>::GetInstance();
            const ClassMeta* const meta = factory.FindMeta(StringView(*type));
            if (meta == nullptr) {
                call.Fail(ReflectionControlErrors::kUnknownType, Format("there is no component type '{}'", ShownClientText(*type)));
                return;
            }
            const IntrusivePtr<IComponent> component = factory.Create(*meta);
            // The history would replace a component of a type that allows one, and an "add" must destroy nothing
            if (component && !component->AllowsSeveral() && named->node->GetComponent(meta->typeName)) {
                call.Fail(SceneControlErrors::kComponentExists, Format("node '{}' has a component '{}' already", ShownClientText(named->path), meta->typeName));
                return;
            }
            if (!component || !source.history.AddComponent(**scene, *named->node, component)) {
                call.Fail(ControlErrors::kInternalError, "the component was not added");
                return;
            }
            FinishPlace(call, service, **scene, *named, *component, true);
        }

        void HandleSceneRemoveComponent(ControlCall& call, ControlService& service, ComponentsSource& source) {
            const auto request = ReadComponentRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            const auto target = RequireComponent(source.find, *request);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(target->node); !authored) {
                call.Fail(authored.error());
                return;
            }
            // A node keeps one of such a type: a second comes only from a file, and is not the client's to pick
            if (request->index != 0 && !target->component->AllowsSeveral()) {
                call.Fail(ControlErrors::kInvalidParams, "'index' has to be 0: the type allows one component on a node");
                return;
            }
            const StringView type = target->component->GetTypeMeta().typeName;
            const uint32_t ordinal = ComponentOrdinalOf(*target->node.node, *target->component);
            if (!source.history.RemoveComponent(*target->scene, *target->node.node, *target->component)) {
                call.Fail(ControlErrors::kInternalError, "the component was not removed");
                return;
            }
            FinishChange(call, service, *target->scene, target->node, type, ordinal);
        }

        void HandleSceneMoveComponent(ControlCall& call, ControlService& service, ComponentsSource& source) {
            const auto request = ReadComponentRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            if (!FindParam(call.Params(), "to")) {
                call.Fail(ControlErrors::kInvalidParams, "'to' is required: the place among the components of the type, from 0");
                return;
            }
            const auto target = RequireComponent(source.find, *request);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(target->node); !authored) {
                call.Fail(authored.error());
                return;
            }
            SceneNode& node = *target->node.node;
            IComponent& component = *target->component;
            SmallVector<IComponent*, 8> peers;
            for (const IntrusivePtr<IComponent>& held : node.GetComponents()) {
                if (held->GetTypeMeta().typeName == component.GetTypeMeta().typeName) {
                    peers.push_back(held.Get());
                }
            }
            const size_t places = component.AllowsSeveral() ? peers.size() : 1;
            if (request->index >= places) {
                call.Fail(ControlErrors::kInvalidParams, "'index' has to be 0: the type allows one component on a node");
                return;
            }
            const auto to = ReadParamCount(call.Params(), "to", 0, 0, places - 1);
            if (!to) {
                call.Fail(to.error());
                return;
            }
            const bool moves = *to != request->index;
            if (moves && !source.history.MoveComponent(*target->scene, node, component, ComponentIndexOf(node, *peers[*to]))) {
                call.Fail(ControlErrors::kInternalError, "the component was not moved");
                return;
            }
            FinishPlace(call, service, *target->scene, target->node, component, moves);
        }

    }  // namespace

    void RegisterSceneComponentsControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history) {
        const IntrusivePtr<ComponentsSource> source = New<ComponentsSource>(std::move(activeScene), history);
        service.RegisterHandler("scene_add_component", [&service, source](ControlCall& call) { HandleSceneAddComponent(call, service, *source); });
        service.RegisterHandler("scene_remove_component", [&service, source](ControlCall& call) { HandleSceneRemoveComponent(call, service, *source); });
        service.RegisterHandler("scene_move_component", [&service, source](ControlCall& call) { HandleSceneMoveComponent(call, service, *source); });

        const ControlParamInfo node{"node", "any", true, "The path (a string) or the id (an integer) of the node, as in scene_get"};
        const ControlParamInfo component{"component", "string", true, "The type name of a component of the node"};
        service.DescribeMethod(
            "scene_add_component",
            {"Gives a node of the active scene a component with its default fields, as an undoable edit",
             {node,
              {"type", "string", true,
               "A component type as list_types {\"base\": \"IComponent\", \"creatable\": true} names them; only a type that allows several (ScriptComponent) is added to a node that holds it"}}});
        service.DescribeMethod("scene_remove_component",
                               {"Takes a component from a node of the active scene, as an undoable edit",
                                {node, component, {"index", "integer", false, "Which of the type, from 0, the default; only a type that allows several takes another than 0"}}});
        service.DescribeMethod(
            "scene_move_component",
            {"Moves a component among those of its type on a node of the active scene, as an undoable edit; scripts run in that order",
             {node, component, {"index", "integer", false, "Which of the type, from 0, the default"}, {"to", "integer", true, "The place among the components of the type it gets, from 0"}}});
    }

}  // namespace BECore
