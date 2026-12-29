#include "SceneControlTarget.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Edit/SceneSnapshot.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    std::expected<ComponentRequest, ControlError> ReadComponentRequest(JsonView params) {
        auto node = RequireParamNode(params);
        if (!node) {
            return std::unexpected(std::move(node.error()));
        }
        auto component = RequireParamString(params, "component");
        if (!component) {
            return std::unexpected(std::move(component.error()));
        }
        const auto index = FindGivenParam(params, "index") ? ReadParamCount(params, "index", 0, 0, Scene::kMaxComponentsPerNode - 1) : std::expected<size_t, ControlError>(0);
        if (!index) {
            return std::unexpected(index.error());
        }
        return ComponentRequest{std::move(*node), std::move(*component), *index};
    }

    std::expected<SceneNodeTarget, ControlError> RequireAuthoredSceneNode(SceneProvider& activeScene, SceneNodeRef ref) {
        const auto scene = RequireActiveScene(activeScene);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        auto node = RequireSceneNode(**scene, std::move(ref));
        if (!node) {
            return std::unexpected(node.error());
        }
        if (const auto authored = RequireAuthoredNode(*node); !authored) {
            return std::unexpected(authored.error());
        }
        return SceneNodeTarget{*scene, std::move(*node)};
    }

    std::expected<ComponentTarget, ControlError> RequireAuthoredComponent(SceneProvider& activeScene, const ComponentRequest& request) {
        auto target = RequireComponent(activeScene, request);
        if (!target) {
            return target;
        }
        if (const auto authored = RequireAuthoredNode(target->node); !authored) {
            return std::unexpected(authored.error());
        }
        return target;
    }

    std::expected<ComponentTarget, ControlError> RequireComponent(SceneProvider& activeScene, const ComponentRequest& request) {
        const auto scene = RequireActiveScene(activeScene);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        auto node = RequireSceneNode(**scene, request.node);
        if (!node) {
            return std::unexpected(node.error());
        }
        const auto component = RequireNodeComponent(*node, request.component, request.index);
        if (!component) {
            return std::unexpected(component.error());
        }
        return ComponentTarget{*scene, std::move(*node), *component};
    }

    std::expected<IComponent*, ControlError> RequireNodeComponent(const NamedSceneNode& node, StringView type, size_t index) {
        size_t left = index;
        for (const auto& component : node.node->GetComponents()) {
            if (component->GetTypeMeta().typeName == type && left-- == 0) {
                return component.Get();
            }
        }
        return std::unexpected(
            MakeControlError(SceneControlErrors::kComponentNotFound, Format("node '{}' has no component '{}' at index {}", ShownClientText(node.path), ShownClientText(type), index)));
    }

    std::expected<void, PropertyError> RequireMayDisable(const IComponent& component, bool wasEnabled, bool enabled) {
        if (wasEnabled && !enabled && !component.CanBeDisabled()) {
            return std::unexpected(PropertyError{PropertyErrorCode::read_only, Format("{}: a {} cannot be switched off", IComponent::kEnabledFieldName, component.GetTypeMeta().typeName)});
        }
        return {};
    }

    std::expected<void, PropertyError> WriteComponentField(IComponent& component, StringView path, const PropertyValue& value, bool authoring) {
        if (path == IComponent::kEnabledFieldName) {
            const bool* const enabled = std::get_if<bool>(&value);
            if (enabled == nullptr) {
                return std::unexpected(PropertyError{PropertyErrorCode::type_mismatch, Format("'{}' takes true or false", IComponent::kEnabledFieldName)});
            }
            if (auto allowed = RequireMayDisable(component, component.IsEnabled(), *enabled); !allowed) {
                return allowed;
            }
            component.SetEnabled(*enabled);
            return {};
        }
        return SetClientProperty(TypedRef::Of(component), path, value, authoring);
    }

    void WriteNodeLayer(Scene& scene, SceneNode& node, int32_t layer, SceneEditHistory* history) {
        // Not a write of the reflected field: only SetLayer() tells the scene to order its draw list again, which the history's step does too
        if (history != nullptr) {
            history->SetNodeLayer(scene, node, layer);
        } else {
            node.SetLayer(layer);
        }
    }

    std::expected<void, ControlError> WriteAsEdit(const ComponentWrite& edit, ControlService& service, FunctionRef<std::expected<PropertyValue, PropertyError>()> read,
                                                  FunctionRef<std::expected<void, ControlError>(SceneEditCapture&)> write) {
        IComponent& component = edit.component;
        const std::expected<PropertyValue, PropertyError> before = read();
        SceneEditCapture capture;
        IComponent* const edited[] = {&component};
        if (edit.history != nullptr) {
            edit.history->BeginEdit(edit.scene, capture, edited);
        }
        if (auto written = write(capture); !written) {
            return written;
        }
        // A path starts with the name of a field of the component: what a write succeeded through
        const StringView field = edit.path.substr(0, edit.path.find_first_of(".["));
        component.OnPropertyWritten(field);
        const StringView type = component.GetTypeMeta().typeName;
        // No merge target: one write is one step, and no gesture joins it
        if (edit.history != nullptr && !edit.history->CommitEdit(edit.scene, capture, Format("Set {} of {}", field, type))) {
            const std::expected<PropertyValue, PropertyError> after = read();
            if (!before || !after || *before != *after) {
                edit.history->MarkChangedOutside();  // a field the history cannot capture
            }
        }
        ReportNodeTouched(service, edit.node, type, field, ComponentOrdinalOf(edit.node, component));
        return {};
    }

}  // namespace BECore
