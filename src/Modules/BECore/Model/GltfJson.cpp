#include "GltfJson.h"

#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/UI/UITidyMessage.h>
#include <cmath>

namespace BECore::GltfJson {

    std::expected<GlbChunks, String> ParseDocument(Span<const uint8_t> bytes, JsonTape& tape) {
        auto chunks = SplitGlb(bytes);
        if (!chunks) {
            return chunks;
        }
        if (const auto parsed = tape.Parse(chunks->json); !parsed) {
            return std::unexpected(Format("the JSON chunk: {} at byte {}", parsed.error().message, parsed.error().offset));
        }
        if (!JsonView(tape, 0).IsObject()) {
            return std::unexpected(String("the JSON chunk is not an object"));
        }
        return chunks;
    }

    std::expected<void, String> CheckRequiredExtensions(JsonView document, StringView supported) {
        const Optional<JsonView> required = document.Find("extensionsRequired");
        if (!required) {
            return {};
        }
        if (!required->IsArray()) {
            return std::unexpected(String("'extensionsRequired' is not an array"));
        }
        for (const JsonView item : required->Items()) {
            if (!item.TextEquals(supported)) {
                String name;
                item.ReadText(name);
                // The name is the file's and the caller logs the refusal
                return std::unexpected(Format("the file requires the extension '{}', which is not supported", UIText::Excerpt(name)));
            }
        }
        return {};
    }

    std::expected<Optional<uint32_t>, String> FindUint(JsonView object, StringView key) {
        const Optional<JsonView> member = object.Find(key);
        if (!member) {
            return Optional<uint32_t>{};
        }
        const Optional<uint64_t> value = member->AsUint64();
        if (!value || *value > std::numeric_limits<uint32_t>::max()) {
            return std::unexpected(Format("'{}' is not a whole number from 0 that fits 32 bits", key));
        }
        return Optional<uint32_t>{static_cast<uint32_t>(*value)};
    }

    std::expected<Optional<uint32_t>, String> FindIndex(JsonView object, StringView key, size_t count) {
        std::expected<Optional<uint32_t>, String> index = FindUint(object, key);
        if (index && *index && **index >= count) {
            return std::unexpected(Format("'{}' is {}, and there are {}", key, **index, count));
        }
        return index;
    }

    std::expected<float, String> ReadFloat(JsonView object, StringView key, float fallback) {
        const Optional<JsonView> member = object.Find(key);
        if (!member) {
            return fallback;
        }
        const Optional<double> value = member->AsDouble();
        if (!value || !std::isfinite(static_cast<float>(*value))) {
            return std::unexpected(Format("'{}' is not a finite number", key));
        }
        return static_cast<float>(*value);
    }

    std::expected<bool, String> ReadBool(JsonView object, StringView key, bool fallback) {
        const Optional<JsonView> member = object.Find(key);
        if (!member) {
            return fallback;
        }
        const Optional<bool> value = member->AsBool();
        if (!value) {
            return std::unexpected(Format("'{}' is not true or false", key));
        }
        return *value;
    }

    std::expected<bool, String> FindFloats(JsonView object, StringView key, Span<float> out) {
        const Optional<JsonView> member = object.Find(key);
        if (!member) {
            return false;
        }
        size_t read = 0;
        if (member->IsArray() && member->Size() == out.size()) {
            for (const JsonView item : member->Items()) {
                const Optional<double> value = item.AsDouble();
                if (!value || !std::isfinite(static_cast<float>(*value))) {
                    break;
                }
                out[read++] = static_cast<float>(*value);
            }
        }
        if (read != out.size()) {
            return std::unexpected(Format("'{}' is not an array of {} finite numbers", key, out.size()));
        }
        return true;
    }

    std::expected<Vector<uint32_t>, String> ReadIndexList(JsonView object, StringView key, size_t count) {
        Vector<uint32_t> indices;
        const Optional<JsonView> member = object.Find(key);
        if (!member) {
            return indices;
        }
        if (!member->IsArray()) {
            return std::unexpected(Format("'{}' is not an array", key));
        }
        indices.reserve(member->Size());
        for (const JsonView item : member->Items()) {
            const Optional<uint64_t> value = item.AsUint64();
            if (!value || *value >= count) {
                return std::unexpected(Format("'{}' holds a value that is not an index into {}", key, count));
            }
            indices.push_back(static_cast<uint32_t>(*value));
        }
        return indices;
    }

    std::expected<PoolString, String> ReadName(JsonView object) {
        const Optional<JsonView> member = object.Find("name");
        if (!member) {
            return PoolString{};
        }
        String text;
        if (!member->ReadText(text)) {
            return std::unexpected(String("'name' is not a string"));
        }
        if (text.size() > ReaderLimits::kMaxPoolStringBytes) {
            return std::unexpected(Format("a name is longer than {} bytes", ReaderLimits::kMaxPoolStringBytes));
        }
        return PoolString::Intern(StringView(text));
    }

    std::expected<Optional<JsonView>, String> FindObject(JsonView object, StringView key) {
        const Optional<JsonView> member = object.Find(key);
        if (member && !member->IsObject()) {
            return std::unexpected(Format("'{}' is not an object", key));
        }
        return member;
    }

    std::expected<Vector<JsonView>, String> ReadObjects(JsonView object, StringView key) {
        Vector<JsonView> items;
        const Optional<JsonView> member = object.Find(key);
        if (!member) {
            return items;
        }
        if (!member->IsArray()) {
            return std::unexpected(Format("'{}' is not an array", key));
        }
        items.reserve(member->Size());
        for (const JsonView item : member->Items()) {
            if (!item.IsObject()) {
                return std::unexpected(Format("'{}' holds a value that is not an object", key));
            }
            items.push_back(item);
        }
        return items;
    }

}  // namespace BECore::GltfJson
