#include "TerminalInsert.h"

namespace BECore {

    String BuildInsertContext(TodoContextInput input, size_t maxBytes) {
        input.log.clear();
        return BuildTodoContext(input, maxBytes);
    }

}  // namespace BECore
