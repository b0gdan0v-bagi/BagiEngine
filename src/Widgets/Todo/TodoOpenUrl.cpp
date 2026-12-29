#include "TodoOpenUrl.h"

#include <BECore/Utils/ToolProcess.h>

namespace BECore {

    String OpenTodoUrl(StringView url) {
        const auto opened = OpenWithSystem(url);
        return opened ? String() : Format("The page could not be opened: {}", opened.error());
    }

}  // namespace BECore
