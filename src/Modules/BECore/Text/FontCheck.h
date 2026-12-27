#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The tables a font can do without that an accepted file has in a form the parser can be given: false for one the file lacks or has damaged
    struct FontOptionalTables {
        bool kern = false;
        bool gpos = false;
        bool name = false;
    };

    /**
     * @brief The check a font file passes before stb_truetype sees it, because that parser follows every offset of the file without checking it.
     *
     * Takes untrusted bytes. An accepted file keeps the parser's reads of the container, the metrics, the character map and the outlines (TrueType
     * or CFF) inside @p data, and a composite glyph or a charstring costs bounded work. The same holds for the kerning and name tables that the result
     * names; the caller keeps the parser off the others. A further call of stb_truetype needs the data it reads checked here first.
     *
     * @p data may be rewritten where a sound font would still take the parser wrong: the search fields of a format 4 character map, and a last
     * contour of one point off the curve. So the parser must read the very bytes that were passed. The error is a sentence for a log.
     */
    [[nodiscard]] std::expected<FontOptionalTables, StringView> CheckFontData(Span<uint8_t> data);

}  // namespace BECore
