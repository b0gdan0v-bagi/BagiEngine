#pragma once

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Model/GlbContainer.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/**
 * Checked reads of the members of a glTF document. An absent member is not an error (glTF has defaults); a member of the wrong kind or out of
 * range is, with a sentence that names the member.
 */
namespace BECore::GltfJson {

    /// The chunks of a `.glb` whose JSON chunk, an object, is parsed into @p tape: JsonView(tape, 0) is the document while @p bytes live
    [[nodiscard]] std::expected<GlbChunks, String> ParseDocument(Span<const uint8_t> bytes, JsonTape& tape);

    /// Refuses a document whose `extensionsRequired` names anything but @p supported: such a file says it is wrong without it
    [[nodiscard]] std::expected<void, String> CheckRequiredExtensions(JsonView document, StringView supported);

    /// A whole number from 0 that fits 32 bits
    [[nodiscard]] std::expected<Optional<uint32_t>, String> FindUint(JsonView object, StringView key);

    /// FindUint() of an index into a list of @p count things
    [[nodiscard]] std::expected<Optional<uint32_t>, String> FindIndex(JsonView object, StringView key, size_t count);

    /// A number that is finite as a float; @p fallback when the member is absent
    [[nodiscard]] std::expected<float, String> ReadFloat(JsonView object, StringView key, float fallback);

    [[nodiscard]] std::expected<bool, String> ReadBool(JsonView object, StringView key, bool fallback);

    /// An array of exactly `out.size()` numbers, each finite as a float; false, with @p out as it was, when the member is absent
    [[nodiscard]] std::expected<bool, String> FindFloats(JsonView object, StringView key, Span<float> out);

    /// The items of an array of indices into a list of @p count things; none when the member is absent
    [[nodiscard]] std::expected<Vector<uint32_t>, String> ReadIndexList(JsonView object, StringView key, size_t count);

    /// The `name` of @p object, empty when it has none. Refused over ReaderLimits::kMaxPoolStringBytes: the pool never frees
    [[nodiscard]] std::expected<PoolString, String> ReadName(JsonView object);

    [[nodiscard]] std::expected<Optional<JsonView>, String> FindObject(JsonView object, StringView key);

    /// The items of an array of objects; none when the member is absent
    [[nodiscard]] std::expected<Vector<JsonView>, String> ReadObjects(JsonView object, StringView key);

}  // namespace BECore::GltfJson
