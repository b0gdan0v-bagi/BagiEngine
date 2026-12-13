#pragma once

#include <BECore/Control/ControlClient.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <chrono>

namespace BECore {

    class ControlService;
    struct McpTool;

    /// The answer to one MCP message: the JSON text of the response, or nothing for a message that gets none (a notification, a response of the client)
    using McpReplyFn = MoveOnlyFunction<void(Optional<String> response)>;

    /// Stands round the post of a tool call: the call goes to the editor when @p post is run, and is refused when the function returns without running it.
    /// On the thread that took the message
    using McpCallGuard = MoveOnlyFunction<void(const McpTool& tool, FunctionRef<void()> post)>;

    /**
     * @brief Takes one JSON-RPC message of an MCP client and answers it. No transport: Streamable HTTP, without its session and event stream.
     *
     * `initialize`, `ping`, `tools/list` and `tools/call`; every other request is "method not found", which is also how a client of a newer revision
     * learns to fall back to `initialize`. A tool of @p table is the control method of its name, posted to @p service as @p client with the
     * arguments as params; a name that is not in the table is never posted.
     *
     * @p done is called once: before this returns for what needs no editor, else when the service answers, on the main thread (on the calling one after
     * the service was shut down). Never, when the service is destroyed with the call still queued: who waits for it bounds the wait. Any thread.
     * @p guard, when there is one, decides about each call that would reach the service.
     */
    void HandleMcpMessage(const IntrusivePtr<McpTable>& table, StringView message, ControlService& service, const IntrusivePtr<ControlClient>& client, McpReplyFn done, McpCallGuard guard = {});

    /// The answer a transport gives a tool call it stops waiting for after @p waited: a refusal the model reads, which says that the call may still run
    [[nodiscard]] String MakeMcpTimeoutResponse(StringView message, std::chrono::seconds waited);

}  // namespace BECore
