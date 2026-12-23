#pragma once

#include <BECore/Dump/StateDump.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// Text of a dump as a refusal quotes it, cut and printable: it reaches a log and a reply
    [[nodiscard]] String QuoteStateDumpText(StringView text);

    /// Each of @p names once and no other attribute: the exact form of an element of a dump outside its nodes
    [[nodiscard]] std::expected<void, StateDumpError> CheckStateDumpAttributes(pugi::xml_node element, Span<const StringView> names);

    /// Whether @p path names a dump file: a name followed by kStateDumpExtension
    [[nodiscard]] bool IsStateDumpPath(StringView path);

    /**
     * @brief The text of @p dump as a file holds it, stamped with the engine and content versions of this build
     *
     * Invalid for a dump the reader would refuse for its size or its nesting.
     */
    [[nodiscard]] std::expected<String, StateDumpError> SerializeStateDump(const StateDump& dump);

    /**
     * @brief Reads the bytes of a dump file written by this build for the app @p app
     *
     * The bytes are untrusted. An error returns nothing of them. What is inside a part of `body` is checked by the part's own reader.
     */
    [[nodiscard]] std::expected<StateDump, StateDumpError> ParseStateDump(Span<const uint8_t> bytes, StringView app);

    /// SerializeStateDump() written atomically to @p path, which passes IsStateDumpPath()
    [[nodiscard]] std::expected<void, StateDumpError> WriteStateDump(StringView path, const StateDump& dump);

    /// ParseStateDump() of the file @p path, which passes IsStateDumpPath()
    [[nodiscard]] std::expected<StateDump, StateDumpError> ReadStateDump(StringView path, StringView app);

}  // namespace BECore
