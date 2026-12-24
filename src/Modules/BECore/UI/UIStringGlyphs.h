#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UIPlural.h>

namespace BECore {

    class TextCoverage;

    /**
     * @brief Why one string of a string table cannot be drawn, as "ru: the string 'points' [few] holds ...": a script that needs shaping
     * (FindShapingScript), else the first characters that a chain of @p coverage lacks and the family of that chain; nullopt when it can be drawn
     *
     * Line breaks and tabs are the layout's own and are not looked up in a font. @p form names the plural form that @p text is.
     */
    [[nodiscard]] Optional<String> FindUIStringGlyphProblem(const TextCoverage& coverage, StringView language, StringView key, StringView text, Optional<UIPluralCategory> form = std::nullopt);

}  // namespace BECore
