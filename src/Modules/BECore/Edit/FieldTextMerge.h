#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief A three-way merge of the saved form of one field (ReflectedFieldText): what @p mine changed of @p base, made over @p theirs, attribute by
     * attribute, so that two writers of one field that holds several settings both keep theirs
     *
     * A quaternion is taken whole. @p mine is the answer where the three do not have the same elements.
     */
    [[nodiscard]] String MergeFieldText(const String& base, const String& mine, const String& theirs);

}  // namespace BECore
