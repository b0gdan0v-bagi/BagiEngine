#include "SceneControlComponents.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Edit/SceneEditHistory.h>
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

        /// Announces the change, then reports the touch and answers. @p type is the registry's name, which outlives the component
        void FinishChange(ControlCall& call, ControlService& service, Scene& scene, const NamedSceneNode& named, StringView type) {
            SceneEvents::SceneStructureEditedEvent::Emit(&scene);
            ReportNodeTouched(service, *named.node, type);
            SceneComponentAnswer answer;
            answer.component = TextView(type);
            answer.id = named.id;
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
            // The history would replace a component of the type, and an "add" must destroy nothing
            if (named->node->GetComponent(meta->typeName)) {
                call.Fail(SceneControlErrors::kComponentExists, Format("node '{}' has a component '{}' already", ShownClientText(named->path), meta->typeName));
                return;
            }
            if (!source.history.AddComponent(**scene, *named->node, factory.Create(*meta))) {
                call.Fail(ControlErrors::kInternalError, "the component was not added");
                return;
            }
            FinishChange(call, service, **scene, *named, meta->typeName);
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
            // A node and the undo of the history address a component by its type alone, which means the first one
            if (request->index != 0) {
                call.Fail(ControlErrors::kInvalidParams, "'index' has to be 0: only the first component of a type can be removed");
                return;
            }
            const StringView type = target->component->GetTypeMeta().typeName;
            if (!source.history.RemoveComponent(*target->scene, *target->node.node, type)) {
                call.Fail(ControlErrors::kInternalError, "the component was not removed");
                return;
            }
            FinishChange(call, service, *target->scene, target->node, type);
        }

    }  // namespace

    void RegisterSceneComponentsControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history) {
        const IntrusivePtr<ComponentsSource> source = New<ComponentsSource>(std::move(activeScene), history);
        service.RegisterHandler("scene_add_component", [&service, source](ControlCall& call) { HandleSceneAddComponent(call, service, *source); });
        service.RegisterHandler("scene_remove_component", [&service, source](ControlCall& call) { HandleSceneRemoveComponent(call, service, *source); });

        const ControlParamInfo node{"node", "any", true, "The path (a string) or the id (an integer) of the node, as in scene_get"};
        service.DescribeMethod("scene_add_component",
                               {"Gives a node of the active scene a component with its default fields, as an undoable edit",
                                {node, {"type", "string", true, "A component type the node does not hold yet, as list_types {\"base\": \"IComponent\", \"creatable\": true} names them"}}});
        service.DescribeMethod(
            "scene_remove_component",
            {"Takes a component from a node of the active scene, as an undoable edit",
             {node, {"component", "string", true, "The type name of a component of the node"}, {"index", "integer", false, "0, the default: only the first component of a type can be removed"}}});
    }

}  // namespace BECore
