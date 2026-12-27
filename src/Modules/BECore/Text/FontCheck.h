#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief The check a font file passes before stb_truetype sees it, because that parser follows every offset of the file without checking it.
     *
     * Takes untrusted bytes. An accepted file keeps the parser's reads of the container, the metrics and the character map inside @p data. The
     * outlines, kerning, name and CFF data are not checked. A further call of stb_truetype needs the data it reads checked here first.
     *
     * @p data may be rewritten where a sound font would still take the parser wrong: the search fields of a format 4 character map. So the parser
     * must read the very bytes that were passed. The error is a sentence for a log.
     */
    [[nodiscard]] std::expected<void, StringView> CheckFontData(Span<uint8_t> data);

}  // namespace BECore
