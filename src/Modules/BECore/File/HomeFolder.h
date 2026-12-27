#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>

namespace BECore {

    /**
     * The home folder of the user as @p variable, a lookup of environment variables, names it: on Windows `USERPROFILE`, else `HOME`;
     * elsewhere `HOME`. An empty value counts as unset; the result is empty when none is set.
     */
    [[nodiscard]] Path HomeFolder(FunctionRef<StringView(StringView)> variable);

    /**
     * @p text with a leading `~` replaced by @p home: `~` alone, `~/...` and on Windows also `~\...`. The text stays as it is for
     * `~user`, for a `~` further on and for an empty @p home.
     */
    [[nodiscard]] Path ExpandHome(StringView text, const Path& home);

}  // namespace BECore
