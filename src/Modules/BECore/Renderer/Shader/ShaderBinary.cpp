#include "ShaderBinary.h"

#include <bit>
#include <cmath>

namespace BECore {

    namespace {

        void PutU32(Vector<uint8_t>& out, uint32_t value) {
            for (uint32_t shift = 0; shift < 32; shift += 8) {
                out.push_back(static_cast<uint8_t>((value >> shift) & 0xFF));
            }
        }

        void PutText(Vector<uint8_t>& out, StringView text) {
            PutU32(out, static_cast<uint32_t>(text.size()));
            out.insert(out.end(), text.begin(), text.end());
        }

        /// The cursor over the bytes of a file: a read that does not fit is refused and moves nothing
        class Cursor {
        public:
            explicit Cursor(Span<const uint8_t> bytes) : _bytes(bytes) {}

            [[nodiscard]] size_t Left() const {
                return _bytes.size() - _position;
            }

            [[nodiscard]] bool ReadU8(uint8_t& value) {
                if (Left() < sizeof(uint8_t)) {
                    return false;
                }
                value = _bytes[_position++];
                return true;
            }

            [[nodiscard]] bool ReadU32(uint32_t& value) {
                if (Left() < sizeof(uint32_t)) {
                    return false;
                }
                value = 0;
                for (uint32_t shift = 0; shift < 32; shift += 8) {
                    value |= static_cast<uint32_t>(_bytes[_position++]) << shift;
                }
                return true;
            }

            /// The next @p count bytes, or nothing (and nothing moved) when fewer are left
            [[nodiscard]] Optional<Span<const uint8_t>> Take(size_t count) {
                if (Left() < count) {
                    return std::nullopt;
                }
                const Span<const uint8_t> taken = _bytes.subspan(_position, count);
                _position += count;
                return taken;
            }

        private:
            Span<const uint8_t> _bytes;
            size_t _position = 0;
        };

        std::unexpected<String> Refuse(StringView reason) {
            return std::unexpected(String(reason));
        }

        constexpr StringView kTruncated = "the file ends inside its header";

        bool HasControlCharacter(Span<const uint8_t> text) {
            for (const uint8_t letter : text) {
                if (letter < ' ' || letter == 0x7F) {
                    return true;
                }
            }
            return false;
        }

        std::expected<String, String> ReadMemberName(Cursor& cursor) {
            uint32_t length = 0;
            if (!cursor.ReadU32(length)) {
                return Refuse(kTruncated);
            }
            if (length == 0 || length > kMaxShaderMemberNameBytes) {
                return Refuse("a parameter or texture name is empty or too long");
            }
            const Optional<Span<const uint8_t>> name = cursor.Take(length);
            if (!name) {
                return Refuse(kTruncated);
            }
            if (HasControlCharacter(*name)) {
                return Refuse("a parameter or texture name holds a control character");
            }
            return String(reinterpret_cast<const char*>(name->data()), name->size());
        }

        std::expected<ShaderParameter, String> ReadParameter(Cursor& cursor, uint32_t drawConstantsSize) {
            auto name = ReadMemberName(cursor);
            if (!name) {
                return std::unexpected(std::move(name.error()));
            }
            ShaderParameter parameter;
            parameter.name = std::move(*name);
            uint8_t components = 0;
            if (!cursor.ReadU32(parameter.offset) || !cursor.ReadU8(components)) {
                return Refuse(kTruncated);
            }
            if (components == 0 || components > parameter.defaultValue.size()) {
                return Refuse("a parameter has no component or more than four");
            }
            parameter.components = components;
            if (parameter.offset % sizeof(float) != 0 || parameter.offset > drawConstantsSize || components * sizeof(float) > drawConstantsSize - parameter.offset) {
                return Refuse("a parameter lies outside the draw block");
            }
            for (float& value : parameter.defaultValue) {
                uint32_t bits = 0;
                if (!cursor.ReadU32(bits)) {
                    return Refuse(kTruncated);
                }
                value = std::bit_cast<float>(bits);
                if (!std::isfinite(value)) {
                    return Refuse("a parameter's default is not finite");
                }
            }
            uint8_t color = 0;
            if (!cursor.ReadU8(color)) {
                return Refuse(kTruncated);
            }
            if (color > 1) {
                return Refuse("a parameter's colour mark is neither 0 nor 1");
            }
            parameter.color = color == 1;
            return parameter;
        }

        /// The texture names and the parameters, after the fixed fields and the vertex locations of @p reflection
        std::expected<void, String> ReadMembers(Cursor& cursor, ShaderReflection& reflection) {
            uint32_t textureCount = 0;
            if (!cursor.ReadU32(textureCount)) {
                return Refuse(kTruncated);
            }
            if (textureCount != reflection.textureSlots) {
                return Refuse("the texture names are not as many as the texture slots");
            }
            for (uint32_t i = 0; i < textureCount; ++i) {
                auto name = ReadMemberName(cursor);
                if (!name) {
                    return std::unexpected(std::move(name.error()));
                }
                reflection.textureNames.push_back(std::move(*name));
            }
            uint32_t parameterCount = 0;
            if (!cursor.ReadU32(parameterCount)) {
                return Refuse(kTruncated);
            }
            if (parameterCount > kMaxShaderParameters) {
                return Refuse("the shader has more parameters than a draw block holds");
            }
            for (uint32_t i = 0; i < parameterCount; ++i) {
                auto parameter = ReadParameter(cursor, reflection.drawConstantsSize);
                if (!parameter) {
                    return std::unexpected(std::move(parameter.error()));
                }
                reflection.parameters.push_back(std::move(*parameter));
            }
            return {};
        }

        struct BlobEntry {
            ShaderForm form;
            ShaderStage stage;
            uint32_t offset;
            uint32_t size;
        };

    }  // namespace

    Vector<uint8_t> WriteShaderBinary(const CompiledShader& shader) {
        Vector<uint8_t> out;
        out.insert(out.end(), kShaderBinaryMagic.begin(), kShaderBinaryMagic.end());
        PutU32(out, kShaderBinaryVersion);
        PutText(out, shader.name);

        const ShaderReflection& reflection = shader.reflection;
        PutU32(out, reflection.frameConstantsSize);
        PutU32(out, reflection.drawConstantsSize);
        PutU32(out, reflection.textureSlots);
        PutU32(out, reflection.storageStride);
        out.push_back(reflection.fragmentStage ? 1 : 0);
        out.push_back(reflection.screenTexture ? 1 : 0);
        PutU32(out, static_cast<uint32_t>(reflection.vertexLocations.size()));
        for (const uint32_t location : reflection.vertexLocations) {
            PutU32(out, location);
        }
        PutU32(out, static_cast<uint32_t>(reflection.textureNames.size()));
        for (const String& name : reflection.textureNames) {
            PutText(out, name);
        }
        PutU32(out, static_cast<uint32_t>(reflection.parameters.size()));
        for (const ShaderParameter& parameter : reflection.parameters) {
            PutText(out, parameter.name);
            PutU32(out, parameter.offset);
            out.push_back(static_cast<uint8_t>(parameter.components));
            for (const float value : parameter.defaultValue) {
                PutU32(out, std::bit_cast<uint32_t>(value));
            }
            out.push_back(parameter.color ? 1 : 0);
        }

        Vector<BlobEntry> table;
        uint32_t offset = 0;
        for (size_t form = 0; form < kShaderFormCount; ++form) {
            for (size_t stage = 0; stage < kShaderStageCount; ++stage) {
                if (const Vector<uint8_t>* code = shader.blobs.Find(static_cast<ShaderForm>(form), static_cast<ShaderStage>(stage))) {
                    table.push_back({static_cast<ShaderForm>(form), static_cast<ShaderStage>(stage), offset, static_cast<uint32_t>(code->size())});
                    offset += static_cast<uint32_t>(code->size());
                }
            }
        }
        PutU32(out, static_cast<uint32_t>(table.size()));
        for (const BlobEntry& entry : table) {
            out.push_back(static_cast<uint8_t>(entry.form));
            out.push_back(static_cast<uint8_t>(entry.stage));
            PutU32(out, entry.offset);
            PutU32(out, entry.size);
        }
        for (const BlobEntry& entry : table) {
            const Vector<uint8_t>& code = *shader.blobs.Find(entry.form, entry.stage);
            out.insert(out.end(), code.begin(), code.end());
        }
        return out;
    }

    std::expected<CompiledShader, String> ReadShaderBinary(Span<const uint8_t> bytes) {
        if (bytes.size() > kMaxShaderBinaryBytes) {
            return Refuse("the file is larger than a shader binary may be");
        }
        Cursor cursor(bytes);
        const Optional<Span<const uint8_t>> magic = cursor.Take(kShaderBinaryMagic.size());
        if (!magic || !std::equal(magic->begin(), magic->end(), kShaderBinaryMagic.begin())) {
            return Refuse("not a shader binary");
        }
        uint32_t version = 0;
        if (!cursor.ReadU32(version)) {
            return Refuse(kTruncated);
        }
        if (version != kShaderBinaryVersion) {
            return std::unexpected(Format("the shader binary is version {}, this build reads version {}: the file is {}", version, kShaderBinaryVersion,
                                          version < kShaderBinaryVersion ? "older, cook it again" : "newer, update the engine"));
        }

        CompiledShader shader;
        uint32_t nameLength = 0;
        if (!cursor.ReadU32(nameLength)) {
            return Refuse(kTruncated);
        }
        if (nameLength == 0 || nameLength > kMaxShaderNameBytes) {
            return Refuse("the shader name is empty or too long");
        }
        const Optional<Span<const uint8_t>> name = cursor.Take(nameLength);
        if (!name) {
            return Refuse(kTruncated);
        }
        if (HasControlCharacter(*name)) {
            return Refuse("the shader name holds a control character");
        }
        shader.name.assign(reinterpret_cast<const char*>(name->data()), name->size());

        ShaderReflection& reflection = shader.reflection;
        uint8_t fragmentStage = 0;
        uint8_t screenTexture = 0;
        uint32_t locationCount = 0;
        if (!cursor.ReadU32(reflection.frameConstantsSize) || !cursor.ReadU32(reflection.drawConstantsSize) || !cursor.ReadU32(reflection.textureSlots) || !cursor.ReadU32(reflection.storageStride) ||
            !cursor.ReadU8(fragmentStage) || !cursor.ReadU8(screenTexture) || !cursor.ReadU32(locationCount)) {
            return Refuse(kTruncated);
        }
        if (fragmentStage > 1) {
            return Refuse("the fragment stage flag is neither 0 nor 1");
        }
        reflection.fragmentStage = fragmentStage == 1;
        if (screenTexture > 1) {
            return Refuse("the screen texture flag is neither 0 nor 1");
        }
        reflection.screenTexture = screenTexture == 1;
        if (reflection.textureSlots > kMaxShaderTextureSlots) {
            return Refuse("the shader declares more texture slots than the engine has");
        }
        if (reflection.screenTexture && reflection.textureSlots == 0) {
            return Refuse("the shader has a screen texture and no texture slot");
        }
        if (reflection.ToInterface().NumberedTextureSlots() > kMaxNumberedTextureSlots) {
            return Refuse("the shader declares more numbered texture slots than the engine has");
        }
        if (reflection.drawConstantsSize > kMaxDrawConstantsBytes) {
            return Refuse("the draw block is larger than a draw may have");
        }
        if (locationCount > kMaxShaderVertexLocations) {
            return Refuse("the shader reads more vertex locations than the engine allows");
        }
        if (cursor.Left() / sizeof(uint32_t) < locationCount) {
            return Refuse("the file ends inside the vertex locations");
        }
        reflection.vertexLocations.resize(locationCount);
        for (uint32_t& location : reflection.vertexLocations) {
            if (!cursor.ReadU32(location)) {
                return Refuse("the file ends inside the vertex locations");
            }
        }

        if (auto members = ReadMembers(cursor, reflection); !members) {
            return std::unexpected(std::move(members.error()));
        }

        uint32_t blobCount = 0;
        if (!cursor.ReadU32(blobCount)) {
            return Refuse(kTruncated);
        }
        if (blobCount == 0 || blobCount > kMaxShaderBlobs) {
            return Refuse("the blob count is zero or over the limit");
        }
        constexpr size_t kTableEntryBytes = 2 * sizeof(uint8_t) + 2 * sizeof(uint32_t);
        if (cursor.Left() / kTableEntryBytes < blobCount) {
            return Refuse("the file ends inside the blob table");
        }
        Vector<BlobEntry> table;
        table.reserve(blobCount);
        size_t previousKey = 0;
        for (uint32_t i = 0; i < blobCount; ++i) {
            uint8_t form = 0;
            uint8_t stage = 0;
            BlobEntry entry{};
            if (!cursor.ReadU8(form) || !cursor.ReadU8(stage) || !cursor.ReadU32(entry.offset) || !cursor.ReadU32(entry.size)) {
                return Refuse("the file ends inside the blob table");
            }
            if (form >= kShaderFormCount || stage >= kShaderStageCount) {
                return Refuse("a blob names a form or a stage this build does not know");
            }
            entry.form = static_cast<ShaderForm>(form);
            entry.stage = static_cast<ShaderStage>(stage);
            const size_t key = form * kShaderStageCount + stage + 1;
            if (key == previousKey) {
                return Refuse("the blob table lists a form and stage twice");
            }
            if (key < previousKey) {
                return Refuse("the blob table is not in the order of form and stage");
            }
            previousKey = key;
            table.push_back(entry);
        }

        // What is left is the blobs, back to back: each starts where the one before ends, and the last ends at the end of the file
        const size_t dataBytes = cursor.Left();
        uint64_t expectedOffset = 0;
        for (const BlobEntry& entry : table) {
            if (entry.size == 0 || entry.size > kMaxShaderBlobBytes) {
                return Refuse("a blob is empty or over the limit");
            }
            if (static_cast<uint64_t>(entry.offset) + entry.size > dataBytes) {
                return Refuse("a blob reaches past the end of the file");
            }
            if (entry.offset != expectedOffset) {
                return Refuse("a blob overlaps another or leaves a gap before it");
            }
            expectedOffset += entry.size;
        }
        if (expectedOffset != dataBytes) {
            return Refuse("the file has bytes after its last blob");
        }

        const Optional<Span<const uint8_t>> data = cursor.Take(dataBytes);
        for (const BlobEntry& entry : table) {
            const Span<const uint8_t> code = data->subspan(entry.offset, entry.size);
            shader.blobs.Set(entry.form, entry.stage, Vector<uint8_t>(code.begin(), code.end()));
        }

        for (size_t form = 0; form < kShaderFormCount; ++form) {
            const bool hasVertex = shader.blobs.Has(static_cast<ShaderForm>(form), ShaderStage::Vertex);
            const bool hasFragment = shader.blobs.Has(static_cast<ShaderForm>(form), ShaderStage::Fragment);
            if (!hasVertex && !hasFragment) {
                continue;
            }
            if (!hasVertex) {
                return Refuse("a form has a fragment blob and no vertex blob");
            }
            if (hasFragment != reflection.fragmentStage) {
                return Refuse("a form's fragment blob does not agree with the fragment stage of the shader");
            }
        }
        return shader;
    }

}  // namespace BECore
