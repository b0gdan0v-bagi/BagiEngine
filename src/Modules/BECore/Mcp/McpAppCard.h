#pragma once

#include <BECore/Mcp/McpAppIdentity.h>
#include <BECore/Mcp/McpTable.h>

namespace BECore {

    /// The topic of `guide` that is no topic of the table: what the program is, put together when it is asked for. A table may not have one of this name
    inline constexpr StringView kMcpAppTopic = "app";

    /// The control request that asks the editor for the program's documents and panels (`app_card`)
    [[nodiscard]] String MakeAppCardRequest();

    /**
     * @brief The text of `guide("app")`: a line that says what follows is data, then the JSON of @p identity with the documents and panels of
     * @p reply, the answer to MakeAppCardRequest(), and the topics of the program's own guide, or why its file is left out
     *
     * An empty, refused or unreadable reply gives the identity and a note in their place: the card never fails.
     */
    [[nodiscard]] String MakeAppCardText(const McpAppIdentity& identity, StringView reply, const Vector<McpAppTopic>& guide = {}, StringView guideError = {});

}  // namespace BECore
