#pragma once

#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class IComponent;
    class NodeFileView;
    class SceneNode;

    /**
     * @brief Turns what the widgets of the node file window changed in the view into the writes the document takes
     *
     * The document has leaf writes only, so an edit that is none (an element inserted into or removed from a list, an `Optional` engaged or emptied,
     * a list or a pointer replaced whole) is refused with the path, and then nothing is written.
     */
    namespace NodeFileEdits {

        /// The leaf writes that turn @p reference into @p edited, `enabled` included, or the text of the refusal; no write for two equal components. Runs a diff: call it when a draw said something
        /// changed
        [[nodiscard]] std::expected<Vector<ContentWrite>, String> CollectWrites(const IComponent& reference, const IComponent& edited);

        /// The writes of the node's own fields (`layer`)
        [[nodiscard]] Vector<ContentWrite> CollectNodeWrites(const SceneNode& reference, const SceneNode& edited);

        /**
         * @brief Writes what differs between the selected node of @p view and its reference into @p document: one `SetMany` per node or component, so one step for an edit of one thing
         *
         * Everything is collected before anything is written, so a refusal of the collecting writes nothing. The error is the text a person is shown: ours, or the
         * document's (a write below a nested instance that no override can say tells to edit the node file of the instance).
         */
        [[nodiscard]] std::expected<void, String> Apply(NodeFileDocument& document, const NodeFileView& view);

    }  // namespace NodeFileEdits

}  // namespace BECore
