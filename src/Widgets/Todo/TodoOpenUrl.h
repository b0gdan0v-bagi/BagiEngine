#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// Hands @p url to the person's browser (`OpenWithSystem`). The caller has decided that the address may be opened; an empty result is success, else
    /// the sentence "The page could not be opened: ..." for a notice. A test of a model sets its own opener instead of calling this.
    [[nodiscard]] String OpenTodoUrl(StringView url);

}  // namespace BECore
