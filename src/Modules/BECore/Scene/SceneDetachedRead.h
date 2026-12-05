#pragma once

#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <pugixml.hpp>

namespace BECore {

    // The parts of a `<scene>` element of a scene file read into objects that are wired into no scene: no component is attached, so reading a scene a
    // second time does nothing to the one that runs. What the readers say comes back as data (node errors are logged too, as DeserializeNode does)

    /// The own fields of a scene, as its element holds them
    struct DetachedSceneFields {
        /// Of the type the element names, a plain Scene when there is no such type, as the loader makes; without nodes
        IntrusivePtr<Scene> scene;
        Vector<DeserializeError> errors;
        Vector<DeserializeError> warnings;
    };

    /// One `<node>` of the `<nodes>` of a scene element
    struct DetachedNode {
        /// Null for a reference that cannot be used, which a load drops
        IntrusivePtr<SceneNode> node;
        /// The segment of the node in a node path (SceneNodePath.h), `[n]` for the n-th namesake read before it; empty for a dropped reference
        String path;
        /// The `ref` of the element, empty for a node written inline
        String ref;
        /// Why the reference cannot be used
        String expansionError;
        /// The patches that were skipped or placed elsewhere, those of a usable reference and of what is nested in the node
        Vector<String> expansionWarnings;
        /// One per reference nested in the node that was dropped, which the node is read without; each names it
        Vector<String> nestedErrors;
        Vector<DeserializeError> errors;
        Vector<DeserializeError> warnings;
    };

    /// The fields of @p sceneEl but its nodes
    [[nodiscard]] DetachedSceneFields ReadSceneFieldsDetached(pugi::xml_node sceneEl, DiagnosticsMode diagnostics);

    /**
     * @brief The `<node>` @p root, the document element of the node file of @p ref, with no path and no reference of its own; the references below it are
     * expanded with the source marked, and its `contentVersion` is the file's and not a key of the node
     *
     * @param loader Reads the node files of those references
     * @param what Names the node in the log messages
     */
    [[nodiscard]] DetachedNode ReadNodeFileDetached(pugi::xml_node root, StringView ref, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what);

    /// The same with no node files to read: a reference below the node is one of DetachedNode::nestedErrors
    [[deprecated("use the overload that takes the reference of the file and a node loader")]] [[nodiscard]] DetachedNode ReadNodeFileDetached(pugi::xml_node root, DiagnosticsMode diagnostics,
                                                                                                                                              StringView what);

    /**
     * @brief The nodes of @p sceneEl, one entry per element of its `<nodes>` in their order (a load makes a node of any of them), references expanded at
     * every depth, below inline nodes too, with the source marked
     *
     * @param what Names the scene in the log messages
     */
    [[nodiscard]] Vector<DetachedNode> ReadSceneNodesDetached(pugi::xml_node sceneEl, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, StringView what);

}  // namespace BECore
