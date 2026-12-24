#pragma once

#include <BECore/File/Path.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <expected>
#include <pugixml.hpp>

namespace BECore {

    class FileSystem;
    class Scene;
    class SceneNode;

    /**
     * @brief Whether the node @p node of @p scene may become a node file (`NodeFileEdit/CLAUDE.md`)
     *
     * Refused, each with a sentence that names the node and the reason: the root, a node of another scene, a generated node or one below a generated
     * node (its maker makes it again), a locked node or one below one, an instance or a node at or below one (its data is its file's plus overrides:
     * "Apply to prefab" is the way). The play session and the remote mode are the caller's to check.
     */
    [[nodiscard]] std::expected<void, String> CheckNodeForFile(const Scene& scene, const SceneNode& node);

    /// Why a text that IsValidNodeRef refuses is no reference of a node file, for a person
    [[nodiscard]] String NotANodeRefText(StringView ref);

    /**
     * @brief The reference of a new node file: a valid one (`IsValidNodeRef`) whose `.xml` and `.bin` exist in no layer of `config`
     *
     * @return The interned reference, else why it cannot be used. A file is never overwritten
     */
    [[nodiscard]] std::expected<PoolString, String> ValidateNewNodeFileRef(const FileSystem& fileSystem, StringView ref);

    /// `nodes/<name of the node>` with every character outside `[A-Za-z0-9_-]` turned to `_`; empty when no character of the name is left: the prefill of a dialog, not yet checked
    [[nodiscard]] String DefaultNodeFileRef(const SceneNode& node);

    /**
     * @brief Writes @p node with its children as the text of a node file into @p out: one `<node>` element, the form of an inline node
     *
     * The instances below @p node stay `<node ref>` with their overrides. Refused when the link of an instance cannot be kept (the sentence names it),
     * and when the written element does not load back with the data of @p node (`HoldsSameData`): nothing of the live node may be lost on the way to
     * the file. A node that CheckNodeForFile refuses is not checked again. @p out gets `contentVersion` as every content file has it.
     *
     * @param loader Reads the node files that the instances below @p node name
     */
    [[nodiscard]] std::expected<void, String> MakeNodeFileDocument(const SceneNode& node, NodeFileLoaderRef loader, pugi::xml_document& out);

    /**
     * @brief Writes @p document as `config/<ref>.xml` into the layer the editor writes to (the content overlay or the project folder)
     *
     * Makes the folders the reference names and replaces nothing: a file that is there is an error.
     *
     * @return The file written, else why it was not
     */
    [[nodiscard]] std::expected<Path, String> WriteNodeFile(const FileSystem& fileSystem, PoolString ref, const pugi::xml_document& document);

}  // namespace BECore
