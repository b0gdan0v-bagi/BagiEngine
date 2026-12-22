#include "SceneControlTarget.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>

namespace BECore {

    namespace {

        /// The serialized name of IComponent::_enabled
        constexpr StringView kEnabledPath = "enabled";

    }  // namespace

    std::expected<size_t, ControlError> ReadParamCount(JsonView params, StringView key, size_t fallback, size_t smallest, size_t largest) {
        if (!FindParam(params, key)) {
            return fallback;
        }
        const Optional<int64_t> number = GetParamInt(params, key);
        if (!number || *number < static_cast<int64_t>(smallest) || *number > static_cast<int64_t>(largest)) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be an integer from {} to {}", key, smallest, largest)));
        }
        return static_cast<size_t>(*number);
    }

    std::expected<ComponentRequest, ControlError> ReadComponentRequest(JsonView params) {
        auto node = RequireParamNode(params);
        if (!node) {
            return std::unexpected(std::move(node.error()));
        }
        auto component = RequireParamString(params, "component");
        if (!component) {
            return std::unexpected(std::move(component.error()));
        }
        const Optional<JsonView> given = FindParam(params, "index");
        const auto index = given && given->IsNull() ? std::expected<size_t, ControlError>(0) : ReadParamCount(params, "index", 0, 0, Scene::kMaxComponentsPerNode - 1);
        if (!index) {
            return std::unexpected(index.error());
        }
        return ComponentRequest{std::move(*node), std::move(*component), *index};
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
            return std::unexpected(PropertyError{PropertyErrorCode::read_only, Format("{}: a {} cannot be switched off", kEnabledPath, component.GetTypeMeta().typeName)});
        }
        return {};
    }

    std::expected<void, PropertyError> WriteComponentField(IComponent& component, StringView path, const PropertyValue& value, bool authoring) {
        if (path == kEnabledPath) {
            const bool* const enabled = std::get_if<bool>(&value);
            if (enabled == nullptr) {
                return std::unexpected(PropertyError{PropertyErrorCode::type_mismatch, Format("'{}' takes true or false", kEnabledPath)});
            }
            if (auto allowed = RequireMayDisable(component, component.IsEnabled(), *enabled); !allowed) {
                return allowed;
            }
            component.SetEnabled(*enabled);
            return {};
        }
        return SetClientProperty(TypedRef::Of(component), path, value, authoring);
    }

}  // namespace BECore
