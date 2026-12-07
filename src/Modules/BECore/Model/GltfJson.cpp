#include "GltfJson.h"

#include <cmath>

namespace BECore::GltfJson {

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
