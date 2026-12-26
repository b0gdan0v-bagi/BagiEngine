#include "SceneControlLists.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Edit/SceneEditCommands.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlPutNew.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIComponent.h>
#include <BECore/UI/UIElement.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlLists.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kTypeKey = "type";
        constexpr StringView kAtKey = "at";
        /// Names the element of `value` in the messages of its check
        constexpr StringView kValueKey = "value";
        constexpr Array<StringView, 7> kInsertParams = {"node", "component", "index", "path", kAtKey, kTypeKey, kValueKey};

        /// What the handlers of one registration share
        struct ListsSource : RefCounted {
            ListsSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory& edits)
                : find(std::move(provider)), authoring(std::move(authoringProvider)), history(edits) {}

            SceneProvider find;
            SceneAuthoringProvider authoring;
            SceneEditHistory& history;
        };

        /// The member @p key of @p params; a `null` one reads as absent
        Optional<JsonView> FindGiven(JsonView params, StringView key) {
            const Optional<JsonView> member = FindParam(params, key);
            return member && !member->IsNull() ? member : Optional<JsonView>{};
        }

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
            if (!FindGiven(params, kAtKey)) {
                return Optional<size_t>{};
            }
            const auto at = ReadParamCount(params, kAtKey, 0, 0, PropertyPathLimits::kMaxIndex);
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

        /// The class of the element @p path takes, for a request that names none
        String MissingTypeMessage(StringView path, bool isPart) {
            return Format("path '{}': 'type' is missing: the class of the new element, a name from list_types(base=\"{}\")", path,
                          isPart ? UIComponent::GetStaticTypeName() : UIElement::GetStaticTypeName());
        }

        /// The default element of the class @p type, or of the list's only one
        std::expected<ListEditResult, ControlError> InsertDefault(ListsSource& source, const ComponentTarget& target, StringView path, Optional<size_t> at, StringView type) {
            auto result = source.history.InsertListElement(*target.scene, *target.component, path, at, type);
            if (result) {
                return *result;
            }
            ControlError refusal = MakePropertyControlError(result.error());
            const auto parsed = ParsePropertyPath(path);
            if (type.empty() && result.error().code == PropertyErrorCode::type_mismatch && target.component->Cast<UICanvasComponent>() != nullptr && parsed && IsCanvasTreeList(*parsed)) {
                refusal.message = MissingTypeMessage(path, parsed->segments.back().text == "components");
            }
            return std::unexpected(std::move(refusal));
        }

        /// @p value, an element entry without `type`, with @p type as that member
        String WithType(JsonView value, StringView type) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member(kTypeKey, type);
            for (const JsonMember& member : value.Members()) {
                String key;
                member.key.ReadText(key);
                writer.Key(key);
                WriteJson(writer, member.value);
            }
            writer.EndObject();
            return text;
        }

        /// The element `value` holds, into an element or component list of a canvas, checked as a new one of `scene_put` is
        std::expected<ListEditResult, ControlError> InsertValue(ListsSource& source, const ComponentTarget& target, StringView path, Optional<size_t> at, StringView type, JsonView value) {
            if (!value.IsObject()) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'value' has to be an object: an element as scene_snapshot shows it"));
            }
            const auto parsed = ParsePropertyPath(path);
            if (!parsed) {
                return std::unexpected(MakePropertyControlError({parsed.error().code, Format("path '{}': {}", path, parsed.error().message)}));
            }
            UICanvasComponent* const canvas = target.component->Cast<UICanvasComponent>();
            if (canvas == nullptr || !IsCanvasTreeList(*parsed)) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, "'value' is taken for the element and component lists of a canvas alone: write another list with scene_put"));
            }
            const bool isPart = parsed->segments.back().text == "components";

            String className(type.data(), type.size());
            const Optional<JsonView> named = value.Find(kTypeKey);
            if (named) {
                String text;
                if (named->ReadText(text)) {
                    if (!type.empty() && StringView(text) != type) {
                        return std::unexpected(
                            MakeControlError(ControlErrors::kInvalidParams, Format("'type' is '{}' and 'value.type' is '{}': give one, or the same", ShownClientText(type), ShownClientText(text))));
                    }
                    className = std::move(text);
                }
            } else if (type.empty()) {
                return std::unexpected(MakePropertyControlError({PropertyErrorCode::type_mismatch, MissingTypeMessage(path, isPart)}));
            }
            String completed;
            JsonTape tape;
            JsonView entry = value;
            if (!named) {
                completed = WithType(value, type);
                if (!tape.Parse(completed).has_value()) {
                    return std::unexpected(MakeControlError(ControlErrors::kInternalError, "'value' cannot be read back"));
                }
                entry = JsonView(tape, 0);
            }

            const bool authoring = source.authoring && source.authoring();
            if (const auto shape = CheckSingleElementEntry(entry, isPart, kValueKey); !shape) {
                return std::unexpected(shape.error());
            }
            if (const auto checked = CheckNewElement(entry, isPart, kValueKey, authoring ? PoolNameMode::SkipUnknown : PoolNameMode::KnownOnly); !checked) {
                return std::unexpected(checked.error());
            }
            // The pool never frees, so everything the insert can be refused for is told before the load that fills it
            if (const auto listed = CheckCanvasTreeInsert(*canvas, *parsed, at, isPart ? StringView(className) : StringView{}); !listed) {
                return std::unexpected(MakePropertyControlError(listed.error()));
            }
            if (authoring) {
                if (const auto checked = CheckNewElement(entry, isPart, kValueKey, PoolNameMode::Intern); !checked) {
                    return std::unexpected(checked.error());
                }
            }
            JsonDeserializer reader;
            reader.Load(entry);
            auto result = source.history.InsertLoadedListElement(*target.scene, *target.component, path, at, reader);
            if (!result) {
                return std::unexpected(MakePropertyControlError(result.error()));
            }
            return *result;
        }

        /// Announces the change, then reports the touch and answers; the refusal when there is no change
        void FinishEdit(ControlCall& call, ControlService& service, const ComponentTarget& target, StringView path, const std::expected<ListEditResult, ControlError>& result) {
            if (!result) {
                call.Fail(result.error());
                return;
            }
            SceneEvents::SceneStructureEditedEvent::Emit(target.scene);
            const StringView type = target.component->GetTypeMeta().typeName;
            // A path starts with the name of a field of the component: what an edit succeeded through
            ReportNodeTouched(service, *target.node.node, type, path.substr(0, path.find_first_of(".[")), ComponentOrdinalOf(*target.node.node, *target.component));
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
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), "scene_list_insert", {kInsertParams.data(), kInsertParams.size()})) {
                call.Fail(*refused);
                return;
            }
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
            if (FindGiven(call.Params(), kTypeKey)) {
                auto text = RequireParamString(call.Params(), kTypeKey);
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
            const Optional<JsonView> value = FindGiven(call.Params(), kValueKey);
            FinishEdit(call, service, *target, request->path, value ? InsertValue(source, *target, request->path, *at, type, *value) : InsertDefault(source, *target, request->path, *at, type));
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
            FinishEdit(call, service, *target, request->path, source.history.RemoveListElement(*target->scene, *target->component, request->path, **at).transform_error(&MakePropertyControlError));
        }

    }  // namespace

    void RegisterSceneListsControl(ControlService& service, SceneProvider activeScene, SceneEditHistory& history, SceneAuthoringProvider authoring) {
        const IntrusivePtr<ListsSource> source = New<ListsSource>(std::move(activeScene), std::move(authoring), history);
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
                                 {"type", "string", false, "The class of the new element, for a list that holds objects of several classes (the elements and UI components of a canvas)"},
                                 {"value", "object", false, "The new element as scene_snapshot shows it, for an element or component list of a canvas; its 'type' may stand for `type`"}}});
        service.DescribeMethod("scene_list_remove",
                               {"Takes an element out of a list of a component, as an undoable edit", {node, component, index, path, {"at", "integer", true, "The position of the element, from 0"}}});
    }

}  // namespace BECore
