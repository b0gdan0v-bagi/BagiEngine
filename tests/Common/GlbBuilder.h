#pragma once

// A `.glb` file in memory, built from JSON text and appended binary blocks

#include <BECore/Format/Format.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <type_traits>

namespace BECore::Tests {

    inline constexpr uint32_t kGlbMagicWord = 0x46546C67;
    inline constexpr uint32_t kGlbJsonChunkType = 0x4E4F534A;
    inline constexpr uint32_t kGlbBinaryChunkType = 0x004E4942;

    template <typename T>
    void AppendBytes(Vector<uint8_t>& out, const T& value) {
        const size_t offset = out.size();
        out.resize(offset + sizeof(T));
        std::memcpy(out.data() + offset, &value, sizeof(T));
    }

    /// A header and the chunks as given: the pieces a test of a malformed file puts together itself
    inline Vector<uint8_t> MakeGlbHeader(uint32_t length, uint32_t magic = kGlbMagicWord, uint32_t version = 2) {
        Vector<uint8_t> file;
        AppendBytes(file, magic);
        AppendBytes(file, version);
        AppendBytes(file, length);
        return file;
    }

    inline void AppendGlbChunk(Vector<uint8_t>& file, uint32_t type, const void* data, size_t size, uint8_t padding) {
        const size_t padded = (size + 3) / 4 * 4;
        AppendBytes(file, static_cast<uint32_t>(padded));
        AppendBytes(file, type);
        const size_t offset = file.size();
        file.resize(offset + padded, padding);
        if (size != 0) {
            std::memcpy(file.data() + offset, data, size);
        }
    }

    /// The file of the JSON text @p json and the BIN chunk @p binary (none when empty)
    inline Vector<uint8_t> MakeGlb(StringView json, Span<const uint8_t> binary) {
        Vector<uint8_t> file = MakeGlbHeader(0);
        AppendGlbChunk(file, kGlbJsonChunkType, json.data(), json.size(), ' ');
        if (!binary.empty()) {
            AppendGlbChunk(file, kGlbBinaryChunkType, binary.data(), binary.size(), 0);
        }
        const uint32_t length = static_cast<uint32_t>(file.size());
        std::memcpy(file.data() + 2 * sizeof(uint32_t), &length, sizeof(length));
        return file;
    }

    /// The binary chunk of a test file, with a bufferView and an accessor for every block added by Accessor()
    class GlbBuilder {
    public:
        /// Appends @p size bytes at a 4-byte boundary as a new bufferView; returns its index
        uint32_t View(const void* data, size_t size, uint32_t byteStride = 0) {
            _binary.resize((_binary.size() + 3) / 4 * 4, 0);
            const size_t offset = _binary.size();
            _binary.resize(offset + size);
            if (size != 0) {
                std::memcpy(_binary.data() + offset, data, size);
            }
            AppendItem(_views, Format(R"({{"buffer":0,"byteOffset":{},"byteLength":{}{}}})", offset, size, byteStride != 0 ? Format(R"(,"byteStride":{})", byteStride) : String{}));
            return _viewCount++;
        }

        /// An accessor given as JSON text; returns its index
        uint32_t RawAccessor(StringView json) {
            AppendItem(_accessors, json);
            return _accessorCount++;
        }

        /// A tightly packed block of @p values as an accessor of type @p type (`VEC3`, ...); returns the accessor's index
        template <typename T>
        uint32_t Accessor(StringView type, Span<const T> values, bool normalized = false) {
            const uint32_t view = View(values.data(), values.size() * sizeof(T));
            return RawAccessor(Format(R"({{"bufferView":{},"componentType":{},"count":{},"type":"{}"{}}})", view, ComponentCode<T>(), values.size() / ComponentsOf(type), type,
                                      normalized ? R"(,"normalized":true)" : ""));
        }

        template <typename T>
        uint32_t Accessor(StringView type, std::initializer_list<T> values, bool normalized = false) {
            return Accessor<T>(type, Span<const T>(values.begin(), values.size()), normalized);
        }

        /// The file whose document has the buffer, the views, the accessors and the members @p members (`"meshes":[...]`)
        [[nodiscard]] Vector<uint8_t> Build(StringView members = {}) const {
            String json = Format(R"({{"asset":{{"version":"2.0"}},"bufferViews":[{}],"accessors":[{}])", _views, _accessors);
            if (!_binary.empty()) {
                AppendFormat(json, R"(,"buffers":[{{"byteLength":{}}}])", _binary.size());
            }
            if (!members.empty()) {
                json += ",";
                json.append(members.data(), members.size());
            }
            json += "}";
            return MakeGlb(json, Binary());
        }

        [[nodiscard]] Span<const uint8_t> Binary() const {
            return {_binary.data(), _binary.size()};
        }

    private:
        template <typename T>
        static constexpr uint32_t ComponentCode() {
            if constexpr (std::is_same_v<T, int8_t>) {
                return 5120;
            } else if constexpr (std::is_same_v<T, uint8_t>) {
                return 5121;
            } else if constexpr (std::is_same_v<T, int16_t>) {
                return 5122;
            } else if constexpr (std::is_same_v<T, uint16_t>) {
                return 5123;
            } else if constexpr (std::is_same_v<T, uint32_t>) {
                return 5125;
            } else {
                static_assert(std::is_same_v<T, float>, "no component type of glTF");
                return 5126;
            }
        }

        static size_t ComponentsOf(StringView type) {
            if (type == "VEC2") {
                return 2;
            }
            if (type == "VEC3") {
                return 3;
            }
            if (type == "VEC4") {
                return 4;
            }
            return type == "MAT4" ? 16 : 1;
        }

        static void AppendItem(String& list, StringView item) {
            if (!list.empty()) {
                list += ",";
            }
            list.append(item.data(), item.size());
        }

        Vector<uint8_t> _binary;
        String _views;
        String _accessors;
        uint32_t _viewCount = 0;
        uint32_t _accessorCount = 0;
    };

    /// A flat square of 128 triangles in one mesh of one node: enough to get levels of detail
    inline Vector<uint8_t> MakeGridGlb() {
        constexpr uint16_t kCells = 8;
        Vector<float> positions;
        Vector<uint16_t> indices;
        for (uint16_t y = 0; y <= kCells; ++y) {
            for (uint16_t x = 0; x <= kCells; ++x) {
                for (const float value : {static_cast<float>(x), static_cast<float>(y), 0.0f}) {
                    positions.push_back(value);
                }
            }
        }
        for (uint16_t y = 0; y < kCells; ++y) {
            for (uint16_t x = 0; x < kCells; ++x) {
                const auto corner = static_cast<uint16_t>(y * (kCells + 1) + x);
                const auto above = static_cast<uint16_t>(corner + kCells + 1);
                for (const uint16_t index : {corner, static_cast<uint16_t>(corner + 1), static_cast<uint16_t>(above + 1), corner, static_cast<uint16_t>(above + 1), above}) {
                    indices.push_back(index);
                }
            }
        }
        GlbBuilder glb;
        const uint32_t position = glb.Accessor<float>("VEC3", Span<const float>(positions.data(), positions.size()));
        const uint32_t index = glb.Accessor<uint16_t>("SCALAR", Span<const uint16_t>(indices.data(), indices.size()));
        return glb.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", position, index));
    }

}  // namespace BECore::Tests
