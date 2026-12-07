#pragma once

#include <BECore/Config/XmlNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <pugixml.hpp>

namespace BECore {

    class BinarySerializer;

    // The cook of a scene or a node document that need not be the file on disk. Nothing is written to disk and no node is wired into a scene, so no
    // component is attached and the program that runs the content is not acted on. Any finding is what would fail the file in CookContent

    /**
     * @brief Reads @p root, the document element of the node file of the stem @p stem, as the cook does and writes it into @p writer as a cooked node file
     *
     * The references the node file nests are expanded and written as the instances they load as, each with its `sourceRef`.
     * Appends what is wrong to @p findings, a line each, what their expansion met included (a cycle, a patch without a target); with any, nothing is
     * written.
     *
     * @param ref The reference of the file itself, which none below it may name
     * @param loader Reads the node files of the references
     */
    void CookNodeDocument(StringView stem, const XmlNode& root, StringView ref, NodeFileLoaderRef loader, BinarySerializer& writer, Vector<String>& findings);

    /// The same with no node files to read: a reference in the document is a finding
    [[deprecated("use the overload that takes the reference of the file and a node loader")]]
    void CookNodeDocument(StringView stem, const XmlNode& root, BinarySerializer& writer, Vector<String>& findings);

    /// A finding of the cook of a scene
    struct SceneCookFinding {
        /// DetachedNode::path of the node it is in, empty for the scene's own fields and for a reference that cannot be used
        String node;
        String message;
    };

    /**
     * @brief What a cook finds in the `<scene>` @p sceneEl of the scene file whose document element is @p configRoot: the content version, the node
     * references, the scene's fields and each of its nodes, read strictly and written into a serializer that is dropped
     *
     * @param loader Reads the node files of the references
     * @param stem The stem of the scene file, for the messages
     */
    [[nodiscard]] Vector<SceneCookFinding> CookSceneElement(pugi::xml_node configRoot, pugi::xml_node sceneEl, NodeFileLoaderRef loader, StringView stem);

}  // namespace BECore
