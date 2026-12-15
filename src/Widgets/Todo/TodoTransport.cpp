#include "TodoTransport.h"

#include <Widgets/Todo/HttpTodoTransport.h>
#include <Widgets/Todo/NullTodoTransport.h>

namespace BECore {

    UniquePtr<ITodoTransport> MakeDesktopTodoTransport() {
#if BE_WITH_REMOTE_CONTROL
        return MakeUnique<HttpTodoTransport>();
#else
        return MakeUnique<NullTodoTransport>();
#endif
    }

}  // namespace BECore
