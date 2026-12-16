#include "NullTodoTransport.h"

namespace BECore {

    void NullTodoTransport::Start(TodoRequest request) {
        TodoReply reply;
        reply.tag = request.tag;
        reply.failure = TodoFailure::Offline;
        reply.text = "no sockets in this build";
        _reply = std::move(reply);
    }

    Optional<TodoReply> NullTodoTransport::TakeReply() {
        Optional<TodoReply> reply = std::move(_reply);
        _reply.reset();
        return reply;
    }

    void NullTodoTransport::Cancel() {
        _reply.reset();
    }

}  // namespace BECore
