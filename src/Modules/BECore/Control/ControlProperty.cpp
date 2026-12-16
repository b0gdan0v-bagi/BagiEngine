#include "ControlProperty.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <cmath>

namespace BECore {

    namespace {

        std::unexpected<ControlError> InvalidValue(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// Both forms of a path, so that each keeps the errors of SetProperty for its own
        template <typename TPath>
        std::expected<void, PropertyError> SetAsClient(TypedRef root, const TPath& path, const PropertyValue& value, bool authoring) {
            const String* const text = std::get_if<String>(&value);
            const SetOptions options{.allowInterning = text != nullptr && ((authoring && text->size() <= ReaderLimits::kMaxPoolStringBytes) || PoolString::Find(StringView(*text)).has_value())};
            std::expected<void, PropertyError> written = SetProperty(root, path, value, options);
            if (!written && written.error().code == PropertyErrorCode::interning) {
                written.error().message = authoring ? Format("a new name is at most {} bytes: a longer one would not load back", ReaderLimits::kMaxPoolStringBytes)
                                                    : String("outside the editor run mode a name field takes only a text the program already knows, so that a client cannot grow the string pool");
            }
            return written;
        }

    }  // namespace

    Optional<PropertyValue> ScalarPropertyValue(JsonView value) {
        switch (value.Kind()) {
            case JsonKind::Bool:
                return PropertyValue(std::in_place_type<bool>, *value.AsBool());
            case JsonKind::Integer: {
                if (const Optional<int64_t> number = value.AsInt64()) {
                    return PropertyValue(std::in_place_type<int64_t>, *number);
                }
                if (const Optional<uint64_t> number = value.AsUint64()) {
                    return PropertyValue(std::in_place_type<uint64_t>, *number);
                }
                [[fallthrough]];
            }
            case JsonKind::Number: {
                const Optional<double> number = value.AsDouble();
                if (!number || !std::isfinite(*number)) {
                    return std::nullopt;
                }
                return PropertyValue(std::in_place_type<double>, *number);
            }
            case JsonKind::String: {
                String text;
                value.ReadText(text);
                return PropertyValue(std::in_place_type<String>, std::move(text));
            }
            case JsonKind::Null:
            case JsonKind::Array:
            case JsonKind::Object:
                break;
        }
        return std::nullopt;
    }

    std::expected<PropertyValue, ControlError> ReadPropertyValue(JsonView params) {
        const Optional<JsonView> value = FindParam(params, "value");
        if (!value) {
            return InvalidValue("'value' is missing");
        }
        if (Optional<PropertyValue> scalar = ScalarPropertyValue(*value)) {
            return std::move(*scalar);
        }
        if (value->Kind() == JsonKind::Integer || value->Kind() == JsonKind::Number) {
            return InvalidValue("'value' has to be a finite number");
        }
        return InvalidValue("'value' has to be a boolean, a number or a string");
    }

    void WritePropertyValue(JsonWriter& writer, const PropertyValue& value) {
        std::visit(
            [&writer](const auto& held) {
                using Held = std::decay_t<decltype(held)>;
                if constexpr (std::is_same_v<Held, String>) {
                    writer.Value(StringView(held));
                } else {
                    writer.Value(held);
                }
            },
            value);
    }

    std::expected<void, PropertyError> SetClientProperty(TypedRef root, StringView path, const PropertyValue& value, bool authoring) {
        return SetAsClient(root, path, value, authoring);
    }

    std::expected<void, PropertyError> SetClientProperty(TypedRef root, const PropertyPath& path, const PropertyValue& value, bool authoring) {
        return SetAsClient(root, path, value, authoring);
    }

    ControlError MakePropertyControlError(const PropertyError& error) {
        const PropertyErrorCode code = error.code == PropertyErrorCode::too_long ? PropertyErrorCode::invalid_path : error.code;
        return MakeControlError(EnumUtils<PropertyErrorCode>::ToString(code), error.message);
    }

}  // namespace BECore
