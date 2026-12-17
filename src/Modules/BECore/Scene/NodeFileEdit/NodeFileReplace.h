#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class FileSystem;
    class Scene;
    class SceneEditHistory;
    class SceneNode;

    /**
     * @brief Writes @p node as the node file @p ref and replaces it, at its place in the tree, by an instance of that file: one step of @p history
     *
     * In this order: no group of @p history open (a client's group would swallow the step), CheckNodeForFile, ValidateNewNodeFileRef,
     * MakeNodeFileDocument, WriteNodeFile; then, as one group, the instance is made at the index of @p node and recorded, and @p node is removed. The
     * instance must hold the data of @p node (`HoldsSameData`), else the group is taken back, the file is removed again and the scene is as it was.
     * An Undo gives @p node back with its children; the file stays on disk.
     *
     * @param node A node of @p scene; the scene holds it no more after a success, whoever else holds it keeps it
     * @return The instance, which @p scene holds; else why nothing changed
     */
    [[nodiscard]] std::expected<SceneNode*, String> ReplaceNodeByNodeFile(SceneEditHistory& history, Scene& scene, SceneNode& node, PoolString ref, const FileSystem& fileSystem,
                                                                          NodeFileLoaderRef loader);

}  // namespace BECore
