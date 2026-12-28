#include "ControlProperty.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <cmath>

namespace BECore {

    namespace {

        /// Both forms of a path, so that each keeps the errors of SetProperty for its own
        template <typename TPath>
        std::expected<void, PropertyError> SetAsClient(TypedRef root, const TPath& path, const PropertyValue& value, bool authoring) {
            const String* const text = std::get_if<String>(&value);
            if (text != nullptr && text->find('\0') != String::npos) {
                return std::unexpected(PropertyError{PropertyErrorCode::out_of_range, "a text holds no NUL byte: a saved XML file would keep it only up to that byte"});
            }
            const bool control = text != nullptr && HasControlCharacter(StringView(*text));
            const bool newAllowed = authoring && !control && text != nullptr && text->size() <= ReaderLimits::kMaxPoolStringBytes;
            const SetOptions options{.allowInterning = text != nullptr && (newAllowed || PoolString::Find(StringView(*text)).has_value())};
            std::expected<void, PropertyError> written = SetProperty(root, path, value, options);
            if (!written && written.error().code == PropertyErrorCode::interning) {
                if (!authoring) {
                    written.error().message = "outside the editor run mode a name field takes only a text the program already knows, so that a client cannot grow the string pool";
                } else if (control) {
                    written.error().message = "a new name holds no control character";
                } else {
                    written.error().message = Format("a new name is at most {} bytes: a longer one would not load back", ReaderLimits::kMaxPoolStringBytes);
                }
            }
            return written;
        }

    }  // namespace

    bool HasControlCharacter(StringView text) {
        constexpr uint8_t kFirstPrintable = 0x20;
        constexpr uint8_t kDelete = 0x7F;
        constexpr uint8_t kC1Lead = 0xC2;
        constexpr uint8_t kC1Last = 0x9F;
        uint8_t previous = 0;
        for (const char symbol : text) {
            // The bytes of a UTF-8 sequence are negative where `char` is signed, so they are compared unsigned
            const auto byte = static_cast<uint8_t>(symbol);
            if (byte < kFirstPrintable || byte == kDelete || (previous == kC1Lead && byte <= kC1Last)) {
                return true;
            }
            previous = byte;
        }
        return false;
    }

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
            return RefuseInvalidParams("'value' is missing");
        }
        if (Optional<PropertyValue> scalar = ScalarPropertyValue(*value)) {
            return std::move(*scalar);
        }
        if (value->Kind() == JsonKind::Integer || value->Kind() == JsonKind::Number) {
            return RefuseInvalidParams("'value' has to be a finite number");
        }
        return RefuseInvalidParams("'value' has to be a boolean, a number or a string");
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

    std::unexpected<ControlError> RefuseProperty(PropertyErrorCode code, String message) {
        return std::unexpected(MakePropertyControlError({code, std::move(message)}));
    }

}  // namespace BECore
