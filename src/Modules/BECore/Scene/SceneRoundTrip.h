#pragma once

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <pugixml.hpp>

namespace BECore {

    class ContentFindings;
    class Scene;

    /// An error a reader gave for a part of a `<scene>`
    struct SceneReadError {
        /// DetachedNode::path of the node it is in, empty for the scene's own fields
        String node;
        DeserializeError error;
    };

    /**
     * @brief Reads @p savedScene, the `<scene>` that a save of @p scene wrote, back into detached objects and adds every difference from @p scene to
     * @p findings as an error of the kind `RoundTrip`
     *
     * Nothing is wired and @p scene is only read. What is compared: `.claude/rules/control-validate-api.md`, "The round trip".
     *
     * @param loader Reads the node files of the references
     * @param reported The errors the caller has named already; any other error of the read of @p savedScene is a finding too
     */
    void CheckSceneRoundTrip(Scene& scene, pugi::xml_node savedScene, NodeFileLoaderRef loader, DiagnosticsMode diagnostics, const Vector<SceneReadError>& reported, ContentFindings& findings);

}  // namespace BECore
