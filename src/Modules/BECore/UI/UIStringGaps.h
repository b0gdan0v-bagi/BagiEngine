#pragma once

#include <BECore/Types/Types.h>
#include <BECore/UI/UIPlural.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// One string of a string table, as FindUIStringGaps() reads it
    struct UIStringGapSource {
        size_t language = 0;  ///< the index of its language
        StringView key;
        bool hasText = false;            ///< it has a plain text
        UIPlural::Categories forms = 0;  ///< the plural forms it has
    };

    CORE_ENUM(UIStringGapKind, uint8_t, UnknownRules, MissingKey, MissingForms)

    /// What a string table lacks
    struct UIStringGap {
        UIStringGapKind kind = UIStringGapKind::MissingKey;
        size_t language = 0;      ///< the index of the language that lacks it
        Optional<size_t> source;  ///< the index of the string that lacks forms; none for the other kinds
        String key;               ///< empty for `UnknownRules`
        String message;           ///< "ru: the string 'points' lacks few, many"
    };

    /**
     * @brief The gaps of a string table over all its languages, ordered by language and then by key
     *
     * - `MissingKey`: a key that one language has and this one lacks.
     * - `MissingForms`: a key that has forms in any language, and this one has it without a form that its plural rules can ask for. A plain text counts as `other` only.
     * - `UnknownRules`: a language whose plural rules `UIPlural` does not know, in a table that has forms.
     *
     * A source with neither a text nor a form is no string, and of two sources of one key and language the first counts, as `UIStrings` reads a file. Interns nothing.
     */
    [[nodiscard]] Vector<UIStringGap> FindUIStringGaps(Span<const StringView> languages, Span<const UIStringGapSource> strings);

}  // namespace BECore
