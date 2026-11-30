#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <cstdint>
#include <expected>

namespace BECore {

    class IComponent;

    // A ContentAddress below the root node of a document that holds nodes. With a `component`, `path` is a property of it, with the values, refusals and
    // codes of `scene_get` and `scene_set`; without one it is `layer` or `name` (read only) of the node

    /// What an address names below a root
    struct SceneDocumentTarget {
        NamedSceneNode node;
        IComponent* component = nullptr;  ///< Null when the address names none
    };

    /**
     * @brief The node of @p address below @p root, the root itself for an address without one, and the component it names there
     *
     * `node_not_found`, `component_not_found` or the `invalid_params` of a bad node path; a refusal calls the tree @p treeKind and @p treeName.
     */
    [[nodiscard]] std::expected<SceneDocumentTarget, ControlError> RequireDocumentTarget(SceneNode& root, const ContentAddress& address, StringView treeKind, StringView treeName);

    /// The leaf @p path of @p target
    [[nodiscard]] std::expected<PropertyValue, ControlError> ReadDocumentValue(const SceneDocumentTarget& target, StringView path);

    /**
     * @brief Writes the leaf @p path of @p target; a refused write changes nothing
     *
     * A field of a component goes by WriteComponentField(), so by @p authoring; the caller tells the component of the write (OnPropertyWritten). The
     * layer of a node goes to @p setLayer, so that the caller says whether it is a step of a history.
     */
    [[nodiscard]] std::expected<void, ControlError> WriteDocumentValue(const SceneDocumentTarget& target, StringView path, const PropertyValue& value, bool authoring,
                                                                       FunctionRef<void(SceneNode&, int32_t)> setLayer);

    /**
     * @brief Writes what @p target and @p path name as one JSON value in the shapes of the reflection pair: the node, with a component its fields, and with
     * a path what it names (WriteSnapshotPart for more than a leaf). Nothing is written on an error
     */
    [[nodiscard]] std::expected<void, ControlError> WriteDocumentSnapshot(const SceneDocumentTarget& target, StringView path, JsonWriter& writer);

}  // namespace BECore
