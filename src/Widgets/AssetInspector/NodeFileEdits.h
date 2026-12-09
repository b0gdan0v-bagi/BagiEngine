#pragma once

#include <BECore/Scene/NodeFileDocument.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class NodeFileView;

    /**
     * @brief Turns what the widgets of the node file window changed in the view into the writes the document takes (collected by `NodeFileWrites`)
     */
    namespace NodeFileEdits {

        /**
         * @brief Writes what differs between the selected node of @p view and its reference into @p document: one `SetMany` per node or component, so one step for an edit of one thing
         *
         * Everything is collected before anything is written, so a refusal of the collecting writes nothing. The error is the text a person is shown: ours, or the
         * document's (a write below a nested instance that no override can say tells to edit the node file of the instance).
         */
        [[nodiscard]] std::expected<void, String> Apply(NodeFileDocument& document, const NodeFileView& view);

    }  // namespace NodeFileEdits

}  // namespace BECore
