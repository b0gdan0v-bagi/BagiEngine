#include "SceneControlLists.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlLists.gen.hpp>

namespace BECore {

    namespace {

        /// What the handlers of one registration share
        struct ListsSource : RefCounted {
            ListsSource(SceneProvider provider, SceneEditHistory& edits) : find(std::move(provider)), history(edits) {}

            SceneProvider find;
            SceneEditHistory& history;
        };

        /// The list a request names: a path of a component of a node
        struct ListRequestParams {
            ComponentRequest component;
            String path;
        };

        std::expected<ListRequestParams, ControlError> ReadListRequest(JsonView params) {
            auto component = ReadComponentRequest(params);
            if (!component) {
                return std::unexpected(std::move(component.error()));
            }
            auto path = RequireParamString(params, "path");
            if (!path) {
                return std::unexpected(std::move(path.error()));
            }
            return ListRequestParams{std::move(*component), std::move(*path)};
        }

        /// The position `at` of @p params, empty when the member is absent
        std::expected<Optional<size_t>, ControlError> ReadPosition(JsonView params) {
            if (!FindParam(params, "at")) {
                return Optional<size_t>{};
            }
            const auto at = ReadParamCount(params, "at", 0, 0, PropertyPathLimits::kMaxIndex);
            if (!at) {
                return std::unexpected(at.error());
            }
            return Optional<size_t>{*at};
        }

        /// The component whose list is to change, in a node a save keeps
        std::expected<ComponentTarget, ControlError> RequireListTarget(SceneProvider& activeScene, const ComponentRequest& request) {
            auto target = RequireComponent(activeScene, request);
            if (!target) {
                return target;
            }
            if (const auto authored = RequireAuthoredNode(target->node); !authored) {
                return std::unexpected(authored.error());
            }
            return target;
        }

        /// Announces the change, then reports the touch and answers; the refusal of the history when there is no change
        void FinishEdit(ControlCall& call, ControlService& service, const ComponentTarget& target, StringView path, const std::expected<ListEditResult, PropertyError>& result) {
            if (!result) {
                call.Fail(MakePropertyControlError(result.error()));
                return;
            }
            SceneEvents::SceneStructureEditedEvent::Emit(target.scene);
            const StringView type = target.component->GetTypeMeta().typeName;
            // A path starts with the name of a field of the component: what an edit succeeded through
            ReportNodeTouched(service, *target.node.node, type, path.substr(0, path.find_first_of(".[")));
            SceneListAnswer answer;
            answer.at = result->at;
            answer.component = TextView(type);
            answer.id = target.node.id;
            answer.node = TextView(StringView(target.node.path));
            answer.path = TextView(path);
            answer.size = result->size;
            call.ReplyObject(answer);
        }

        void HandleSceneListInsert(ControlCall& call, ControlService& service, ListsSource& source) {
            const auto request = ReadListRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            const auto at = ReadPosition(call.Params());
            if (!at) {
                call.Fail(at.error());
                return;
            }
            String type;
            if (FindParam(call.Params(), "type")) {
                auto text = RequireParamString(call.Params(), "type");
                if (!text) {
                    call.Fail(text.error());
                    return;
                }
                type = std::move(*text);
            }
            const auto target = RequireListTarget(source.find, request->component);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            FinishEdit(call, service, *target, request->path, source.history.InsertListElement(*target->scene, *target->component, request->path, *at, type));
        }

        void HandleSceneListRemove(ControlCall& call, ControlService& service, ListsSource& source) {
            const auto request = ReadListRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            const auto at = ReadPosition(call.Params());
            if (!at) {
                call.Fail(at.error());
                return;
            }
            if (!*at) {
                call.Fail(ControlErrors::kInvalidParams, "'at' names the element to remove and is missing");
                return;
            }
            const auto target = RequireListTarget(source.find, request->component);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            FinishEdit(call, service, *target, request->path, source.history.RemoveListElement(*target->scene, *target->component, request->path, **at));
        }

    }  // namespace

    void RegisterSceneListsControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history) {
        const IntrusivePtr<ListsSource> source = New<ListsSource>(std::move(activeScene), history);
        service.RegisterHandler("scene_list_insert", [&service, source](ControlCall& call) { HandleSceneListInsert(call, service, *source); });
        service.RegisterHandler("scene_list_remove", [&service, source](ControlCall& call) { HandleSceneListRemove(call, service, *source); });

        const ControlParamInfo node{"node", "any", true, "The path (a string) or the id (an integer) of the node, as in scene_get"};
        const ControlParamInfo component{"component", "string", true, "The type name of a component of the node"};
        const ControlParamInfo index{"index", "integer", false, "Which component of that type, from 0"};
        const ControlParamInfo path{"path", "string", true, "The list, a property path as in scene_get that ends at it"};
        service.DescribeMethod("scene_list_insert",
                               {"Puts a new element with default values into a list of a component, as an undoable edit",
                                {node,
                                 component,
                                 index,
                                 path,
                                 {"at", "integer", false, "The position of the new element, from 0; the end without it"},
                                 {"type", "string", false, "The class of the new element, for a list that holds objects of several classes (the elements and UI components of a canvas)"}}});
        service.DescribeMethod("scene_list_remove",
                               {"Takes an element out of a list of a component, as an undoable edit", {node, component, index, path, {"at", "integer", true, "The position of the element, from 0"}}});
    }

}  // namespace BECore
