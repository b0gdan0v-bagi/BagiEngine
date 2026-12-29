#pragma once

#include <BECore/Control/ControlParams.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    class IComponent;
    class SceneEditCapture;
    class SceneEditHistory;

    /// What the handlers of one registration of scene editing methods share
    struct SceneEditSource : RefCounted {
        SceneEditSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory& edits)
            : find(std::move(provider)), authoring(std::move(authoringProvider)), history(edits) {}

        /// False without a provider
        [[nodiscard]] bool IsAuthoring() {
            return authoring && authoring();
        }

        SceneProvider find;
        SceneAuthoringProvider authoring;
        SceneEditHistory& history;
    };

    /// A node of the scene of the moment
    struct SceneNodeTarget {
        Scene* scene = nullptr;
        NamedSceneNode node;
    };

    /// The node @p ref names in the scene of @p activeScene, when a save keeps it; or its `no_scene`, `node_not_found` or `generated_node`
    [[nodiscard]] std::expected<SceneNodeTarget, ControlError> RequireAuthoredSceneNode(SceneProvider& activeScene, SceneNodeRef ref);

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

    /// RequireComponent() in a node a save keeps, else `generated_node`
    [[nodiscard]] std::expected<ComponentTarget, ControlError> RequireAuthoredComponent(SceneProvider& activeScene, const ComponentRequest& request);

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

    /// Writes the layer of @p node of @p scene: a step of @p history, or with null, for what a save leaves out, no step and no unsaved mark
    void WriteNodeLayer(Scene& scene, SceneNode& node, int32_t layer, SceneEditHistory* history);

    /// One write of a control call into a component
    struct ComponentWrite {
        Scene& scene;
        SceneNode& node;
        IComponent& component;
        StringView path;                      ///< what is written; it starts with the name of the field
        SceneEditHistory* history = nullptr;  ///< null for what a save leaves out: no step and no unsaved mark
    };

    /**
     * @brief Runs @p write as one edit of the component of @p edit: a step of its history, the component told of the field, the node touched for @p service
     *
     * @p read reads what the write changes, so that a change the history cannot capture still marks the scene unsaved. A failed @p write is answered
     * as it is and records no step.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteAsEdit(const ComponentWrite& edit, ControlService& service, FunctionRef<std::expected<PropertyValue, PropertyError>()> read,
                                                                FunctionRef<std::expected<void, ControlError>(SceneEditCapture&)> write);

}  // namespace BECore
