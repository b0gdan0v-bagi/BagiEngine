#pragma once

#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

/**
 * Checked reads of the members of a glTF document. An absent member is not an error (glTF has defaults); a member of the wrong kind or out of
 * range is, with a sentence that names the member.
 */
namespace BECore::GltfJson {

    /// A whole number from 0 that fits 32 bits
    [[nodiscard]] std::expected<Optional<uint32_t>, String> FindUint(JsonView object, StringView key);

    /// FindUint() of an index into a list of @p count things
    [[nodiscard]] std::expected<Optional<uint32_t>, String> FindIndex(JsonView object, StringView key, size_t count);

    /// A number that is finite as a float; @p fallback when the member is absent
    [[nodiscard]] std::expected<float, String> ReadFloat(JsonView object, StringView key, float fallback);

    [[nodiscard]] std::expected<bool, String> ReadBool(JsonView object, StringView key, bool fallback);

    [[nodiscard]] std::expected<Optional<JsonView>, String> FindObject(JsonView object, StringView key);

    /// The items of an array of objects; none when the member is absent
    [[nodiscard]] std::expected<Vector<JsonView>, String> ReadObjects(JsonView object, StringView key);

}  // namespace BECore::GltfJson
