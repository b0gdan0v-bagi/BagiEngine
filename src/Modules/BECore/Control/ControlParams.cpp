#include "ControlParams.h"

#include <cmath>

namespace BECore {

    namespace {

        /// Bytes of a client's text that an error message quotes
        constexpr size_t kMaxShownBytes = 64;

        template <typename T>
        constexpr StringView ParamTypeName() {
            if constexpr (std::is_same_v<T, bool>) {
                return "a boolean";
            } else if constexpr (std::is_same_v<T, int64_t>) {
                return "an integer";
            } else if constexpr (std::is_same_v<T, String>) {
                return "a string";
            } else {
                return "a number";
            }
        }

        template <typename T>
        Optional<T> ReadTypedParam(JsonView params, StringView key) {
            if constexpr (std::is_same_v<T, bool>) {
                return GetParamBool(params, key);
            } else if constexpr (std::is_same_v<T, int64_t>) {
                return GetParamInt(params, key);
            } else if constexpr (std::is_same_v<T, String>) {
                return GetParamString(params, key);
            } else if constexpr (std::is_same_v<T, double>) {
                return GetParamNumber(params, key);
            } else {
                const Optional<double> number = GetParamNumber(params, key);
                if (!number || std::abs(*number) > static_cast<double>(std::numeric_limits<float>::max())) {
                    return std::nullopt;
                }
                return static_cast<float>(*number);
            }
        }

        std::unexpected<ControlError> RefuseIntegerRange(StringView key, auto smallest, auto largest) {
            return RefuseInvalidParams(Format("'{}' has to be an integer from {} to {}", key, smallest, largest));
        }

    }  // namespace

    Optional<JsonView> FindParam(JsonView params, StringView key) {
        return params.Find(key);
    }

    Optional<String> GetParamString(JsonView params, StringView key) {
        const Optional<JsonView> member = FindParam(params, key);
        if (!member) {
            return std::nullopt;
        }
        String text;
        if (!member->ReadText(text)) {
            return std::nullopt;
        }
        return text;
    }

    Optional<int64_t> GetParamInt(JsonView params, StringView key) {
        const Optional<JsonView> member = FindParam(params, key);
        return member ? member->AsInt64() : std::nullopt;
    }

    Optional<double> GetParamNumber(JsonView params, StringView key) {
        const Optional<JsonView> member = FindParam(params, key);
        if (!member) {
            return std::nullopt;
        }
        const Optional<double> number = member->AsDouble();
        if (!number || !std::isfinite(*number)) {
            return std::nullopt;
        }
        return number;
    }

    Optional<bool> GetParamBool(JsonView params, StringView key) {
        const Optional<JsonView> member = FindParam(params, key);
        return member ? member->AsBool() : std::nullopt;
    }

    std::expected<String, ControlError> RequireParamString(JsonView params, StringView key) {
        Optional<String> text = GetParamString(params, key);
        if (!text.has_value()) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be a string", key)));
        }
        return std::move(*text);
    }

    String ShownClientText(StringView text) {
        if (text.size() <= kMaxShownBytes) {
            return String(text);
        }
        String shown(text.substr(0, kMaxShownBytes));
        shown += "...";
        return shown;
    }

    Optional<ControlError> CheckParamNames(JsonView params, StringView method, Span<const StringView> names) {
        String key;
        for (const JsonMember member : params.Members()) {
            member.key.ReadText(key);
            bool known = false;
            for (const StringView name : names) {
                known = known || key == name;
            }
            if (!known) {
                String allowed;
                for (const StringView name : names) {
                    allowed.append(allowed.empty() ? "" : ", ");
                    allowed.append(name.data(), name.size());
                }
                return MakeControlError(ControlErrors::kInvalidParams, Format("'{}' is not a parameter of {}: it takes {}", ShownClientText(key), method, allowed));
            }
        }
        return std::nullopt;
    }

    std::unexpected<ControlError> RefuseInvalidParams(String message) {
        return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
    }

    Optional<JsonView> FindGivenParam(JsonView params, StringView key) {
        Optional<JsonView> member = FindParam(params, key);
        if (member && member->IsNull()) {
            return std::nullopt;
        }
        return member;
    }

    template <typename T>
    std::expected<Optional<T>, ControlError> ReadOptionalParam(JsonView params, StringView key) {
        if (!FindGivenParam(params, key)) {
            return Optional<T>();
        }
        Optional<T> value = ReadTypedParam<T>(params, key);
        if (!value) {
            return RefuseInvalidParams(Format("'{}' has to be {}", key, ParamTypeName<T>()));
        }
        return value;
    }

    template std::expected<Optional<bool>, ControlError> ReadOptionalParam<bool>(JsonView params, StringView key);
    template std::expected<Optional<int64_t>, ControlError> ReadOptionalParam<int64_t>(JsonView params, StringView key);
    template std::expected<Optional<double>, ControlError> ReadOptionalParam<double>(JsonView params, StringView key);
    template std::expected<Optional<float>, ControlError> ReadOptionalParam<float>(JsonView params, StringView key);
    template std::expected<Optional<String>, ControlError> ReadOptionalParam<String>(JsonView params, StringView key);

    std::expected<int64_t, ControlError> ReadParamInt(JsonView params, StringView key, int64_t fallback, int64_t smallest, int64_t largest) {
        if (!FindGivenParam(params, key)) {
            return fallback;
        }
        const Optional<int64_t> number = GetParamInt(params, key);
        if (!number || *number < smallest || *number > largest) {
            return RefuseIntegerRange(key, smallest, largest);
        }
        return *number;
    }

    std::expected<size_t, ControlError> ReadParamCount(JsonView params, StringView key, size_t fallback, size_t smallest, size_t largest) {
        if (!FindParam(params, key)) {
            return fallback;
        }
        const Optional<int64_t> number = GetParamInt(params, key);
        if (!number || *number < static_cast<int64_t>(smallest) || *number > static_cast<int64_t>(largest)) {
            return RefuseIntegerRange(key, smallest, largest);
        }
        return static_cast<size_t>(*number);
    }

}  // namespace BECore
