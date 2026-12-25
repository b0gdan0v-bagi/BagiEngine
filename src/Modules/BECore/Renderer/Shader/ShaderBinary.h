#pragma once

#include <BECore/Renderer/Shader/CompiledShader.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /// The first bytes of a `.shaderbin`
    inline constexpr Array<uint8_t, 4> kShaderBinaryMagic{'B', 'S', 'H', 'B'};

    /// The layout of the file below and the list of forms. A reader refuses another version and says which side is older
    inline constexpr uint32_t kShaderBinaryVersion = 4;

    /// What a file may hold. A cooked shader is a few hundred kilobytes; these bound what a file nobody trusts can make the reader allocate
    inline constexpr size_t kMaxShaderBinaryBytes = 64 * 1024 * 1024;
    inline constexpr size_t kMaxShaderBlobBytes = 16 * 1024 * 1024;
    inline constexpr size_t kMaxShaderNameBytes = 256;
    inline constexpr size_t kMaxShaderVertexLocations = 64;
    inline constexpr size_t kMaxShaderBlobs = kShaderFormCount * kShaderStageCount;

    /**
     * @brief The bytes of a `.shaderbin`: one compiled shader, its interface and its code in the forms that were made
     *
     * All numbers are little-endian `uint32_t` unless said. The layout, in order:
     * - the magic, the version;
     * - the name (length, bytes);
     * - the interface: `frameConstantsSize`, `drawConstantsSize`, `textureSlots`, `storageStride`, `fragmentStage` and `screenTexture` (one byte
     *   each, 0 or 1), the vertex locations (count, values), the texture names (count, then each as a length and bytes) and the parameters (count, then per parameter the
     *   name, the offset, the components as one byte, the default as four `float`s by their bits and the colour mark as one byte, 0 or 1);
     * - the blob table (count, then per blob the form and the stage as one byte each, the offset and the size) and the blobs, back to back.
     *
     * The table is in the order of `(form, stage)` and each offset is where the blob before it ends, so one shader has one set of bytes: writing what
     * was read gives the file again. Not the reflection `.bin` of `Reflection/CLAUDE.md`: the blobs are bytes, with no layout hash to stamp.
     */
    [[nodiscard]] Vector<uint8_t> WriteShaderBinary(const CompiledShader& shader);

    /**
     * @brief The shader a `.shaderbin` holds, or the reason it is not one
     *
     * Every length, count and offset is checked against what is left before anything is allocated, and the sizes are bounded by the limits above.
     * A refusal is one short line of printable ASCII that never quotes the file. Refused: another magic or version, a name or a location list over the
     * limit, an unknown form or stage, a repeated or misordered table entry, a blob outside the data or overlapping another, an empty blob, bytes after the
     * last blob, a texture count over `kMaxShaderTextureSlots` or other than the count of names, over `kMaxNumberedTextureSlots` textures that are no
     * screen texture, a screen texture in a shader with no texture, a draw block over `kMaxDrawConstantsBytes`, more
     * than `kMaxShaderParameters` parameters, an empty or too long name of either, a parameter outside the draw block, a default that is not
     * finite, a form without a vertex blob, and a fragment blob in a shader with no fragment stage (or
     * none in one that has it). A form the file lacks is allowed: a cook of fewer forms.
     */
    [[nodiscard]] std::expected<CompiledShader, String> ReadShaderBinary(Span<const uint8_t> bytes);

}  // namespace BECore
