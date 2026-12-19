#pragma once

#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <expected>

namespace BECore {

    class IComponent;

    /// The integer member @p key from @p smallest to @p largest, @p fallback when the member is absent
    [[nodiscard]] std::expected<size_t, ControlError> ReadParamCount(JsonView params, StringView key, size_t fallback, size_t smallest, size_t largest);

    /// The component a request names: its node's `component`-th one of that type (`index`, 0 by default)
    struct ComponentRequest {
        SceneNodeRef node;
        String component;
        size_t index = 0;
    };

    /// The members `node`, `component` and `index` of @p params, or the `invalid_params` of one that is missing or wrong
    [[nodiscard]] std::expected<ComponentRequest, ControlError> ReadComponentRequest(JsonView params);

    /// The @p index-th component of the type @p type on @p node, or the `component_not_found` of none
    [[nodiscard]] std::expected<IComponent*, ControlError> RequireNodeComponent(const NamedSceneNode& node, StringView type, size_t index);

    /// The component a ComponentRequest names in the scene of the moment
    struct ComponentTarget {
        Scene* scene = nullptr;
        NamedSceneNode node;
        IComponent* component = nullptr;
    };

    /// The component @p request names in the scene of @p activeScene, or its `no_scene`, `node_not_found` or `component_not_found`
    [[nodiscard]] std::expected<ComponentTarget, ControlError> RequireComponent(SceneProvider& activeScene, const ComponentRequest& request);

    /**
     * @brief `read_only` naming `enabled` for a write that would switch off a component that cannot be (IComponent::CanBeDisabled())
     *
     * @p wasEnabled and @p enabled are the flag before and after the write, so a value the component already holds passes.
     */
    [[nodiscard]] std::expected<void, PropertyError> RequireMayDisable(const IComponent& component, bool wasEnabled, bool enabled);

    /**
     * @brief The write of a client into a component, by the rules of `SetClientProperty`
     *
     * The hidden field `enabled`, which the generic write refuses, takes a bool and goes through SetEnabled() and so through the component's hook, by
     * RequireMayDisable(). The caller tells the component of the write (OnPropertyWritten).
     */
    [[nodiscard]] std::expected<void, PropertyError> WriteComponentField(IComponent& component, StringView path, const PropertyValue& value, bool authoring);

}  // namespace BECore
