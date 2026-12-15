#pragma once

#include <Widgets/Todo/TodoTransport.h>

namespace BECore {

    /// For a build with no sockets: every request answers Offline, so the tab says so instead of waiting
    class NullTodoTransport final : public ITodoTransport {
    public:
        void Start(TodoRequest request) override;
        [[nodiscard]] Optional<TodoReply> TakeReply() override;
        void Cancel() override;

    private:
        Optional<TodoReply> _reply;
    };

}  // namespace BECore
