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

    /**
     * @brief @p text, in which every part that a draw had set (@p drawn holds it otherwise than @p authored) and that still holds the drawn value takes that
     * of @p now: for a writer that writes a field whole, from what it held before
     *
     * A quaternion is taken whole. Where the four do not have the same elements, the answer is @p now if @p text is @p drawn, else @p text.
     */
    [[nodiscard]] String ReplaceDrawnParts(const String& authored, const String& drawn, const String& text, const String& now);

}  // namespace BECore
