#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Todo/RequestFailure.h>
#include <Widgets/Todo/TodoLogin.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(TodoMethod, uint8_t, Get, Post)

    /// Why a request has no answer from the store; a reply with a failure has no status
    using TodoFailure = RequestFailure;

    /**
     * @brief One request to the store. The address and the token travel in it, so a transport holds neither between calls.
     */
    struct TodoRequest {
        /// The session's own number for it; the reply carries it back
        uint32_t tag = 0;
        TodoMethod method = TodoMethod::Get;
        /// `https://host[:port]` or the loopback `http://` (CheckTodoAddress())
        String address;
        TodoSecret token;
        /// Starts with `/`, printable ASCII without a blank (a query is part of it)
        String path;
        /// Of a `Post`: JSON
        String body;
        /// Of a `Get`: the `ETag` of the answer held, sent as `If-None-Match`; empty sends none
        String etag;
    };

    struct TodoReply {
        uint32_t tag = 0;
        /// The HTTP status; 0 with a failure
        int status = 0;
        String body;
        String etag;
        TodoFailure failure = TodoFailure::None;
        /// A sentence for a log about a failure: never the token, never a text of the server
        String text;
    };

    /**
     * @brief How the Todo tab reaches the store. Main thread only, nothing is called back: the owner polls TakeReply() each frame.
     *
     * One request is in flight at a time: the caller starts the next after it took the reply, or after Cancel(). The reply of a cancelled
     * request may still arrive (failure Cancelled) and is told from the next request's by its tag.
     * The desktop's transport asks over HTTP on a thread of its own (`HttpTodoTransport`); the web editor has no Todo tab yet
     * (`src/Widgets/Todo/CLAUDE.md`).
     */
    class ITodoTransport {
    public:
        virtual ~ITodoTransport() = default;

        virtual void Start(TodoRequest request) = 0;

        /// None while the request is on its way, and when nothing is asked
        [[nodiscard]] virtual Optional<TodoReply> TakeReply() = 0;

        /// Ends the request in flight as soon as it can; a request not yet started is dropped
        virtual void Cancel() = 0;
    };

    /// The desktop editor's transport: HTTP where the build has sockets (`BE_WITH_REMOTE_CONTROL`), else one that answers Offline
    [[nodiscard]] UniquePtr<ITodoTransport> MakeDesktopTodoTransport();

}  // namespace BECore
