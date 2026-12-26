#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Widgets/XmlShape.h>

namespace BECore {

    /// The shape of `config/UIStrings.xml`: the `default` language and the flat lists `language` and, inside one, `string` (`key`, and a `text` or plural forms when there is a
    /// translation)
    [[nodiscard]] const XmlShape& GetUIStringsShape();

    /**
     * @brief What `UIStrings::LoadFromXml` would skip or ignore in @p root, as "where: what"
     *
     * A language needs a unique id, a string a key that `UIStrings::IsValidKey` takes and that its language has not yet, and `default` must name a language.
     * A string has a `text` or forms, not both. One with neither is no problem: it is a gap that the reader skips, as an editor leaves it.
     */
    [[nodiscard]] Vector<String> CheckUIStrings(const XmlShapeElement& root);

    /// The gaps of the table in @p root (`UIStringGaps.h`), each at its string, or at its language when there is none; of the strings and languages `UIStrings` would load
    [[nodiscard]] Vector<XmlShapeWarning> FindUIStringsShapeGaps(const XmlShapeElement& root);

    /**
     * @brief Adds the shape of `UIStrings` to @p registry unless the file has an entry already; called by `XmlShapeDocumentSource`
     *
     * The registered check is CheckUIStrings() and the strings the fonts of FontAtlasLibrary's settings cannot draw (`UIStringGlyphs.h`).
     */
    void AddUIStringsShape(XmlShapeRegistry& registry);

}  // namespace BECore
