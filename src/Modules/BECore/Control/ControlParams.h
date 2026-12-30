#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Types/Types.h>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief Checked readers of the `params` of a control call
     *
     * @p params is the view a handler got from `ControlCall`: an object. Any other value, an absent key or a value of the wrong type reads as
     * nothing and never asserts, because the text is a client's. A handler that has to tell "absent" from "wrong type" asks FindParam first
     * and reads the value it found.
     */

    /// The member @p key of @p params; nullopt when @p params is not an object or has no such member
    [[nodiscard]] Optional<JsonView> FindParam(JsonView params, StringView key);

    /// A string member, decoded (an escape is resolved, an embedded NUL stays); nullopt when absent or not a string
    [[nodiscard]] Optional<String> GetParamString(JsonView params, StringView key);

    /// An integer member that fits `int64_t`; nullopt when absent, not an integer (`1.5`, `"3"` and a bool are not) or past 64 bits
    [[nodiscard]] Optional<int64_t> GetParamInt(JsonView params, StringView key);

    /// An integer or a floating-point member that is finite (`1e999` is nothing, the tape's parse accepts it but the read refuses it); nullopt when absent or not a number
    [[nodiscard]] Optional<double> GetParamNumber(JsonView params, StringView key);

    /// A boolean member; nullopt when absent or not a boolean
    [[nodiscard]] Optional<bool> GetParamBool(JsonView params, StringView key);

    /// A string member the method cannot do without: GetParamString(), or the `invalid_params` that names @p key
    [[nodiscard]] std::expected<String, ControlError> RequireParamString(JsonView params, StringView key);

    /// @p text of a client as an error message quotes it: its start when it is long, a control character as `?`, cut between characters
    [[nodiscard]] String ShownClientText(StringView text);

    /// The `invalid_params` of a member @p method does not take: the whole list @p names of those it does, so a client that guessed a name sees the real ones
    [[nodiscard]] Optional<ControlError> CheckParamNames(JsonView params, StringView method, Span<const StringView> names);

    /// The `invalid_params` refusal of a call, to return from a handler or a reader
    [[nodiscard]] std::unexpected<ControlError> RefuseInvalidParams(String message);

    /// The member @p key of @p params that a client gave: an absent one and a JSON `null` are both nothing
    [[nodiscard]] Optional<JsonView> FindGivenParam(JsonView params, StringView key);

    /**
     * @brief A member that may be left out: empty when absent or `null`, the `invalid_params` that names @p key when of another type
     *
     * @p T is `bool`, `int64_t`, `double`, `float` or `String`. A number has to be finite, and for `float` within the range of the type
     */
    template <typename T>
    [[nodiscard]] std::expected<Optional<T>, ControlError> ReadOptionalParam(JsonView params, StringView key);

    /// An integer member from @p smallest to @p largest, @p fallback when absent or `null`
    [[nodiscard]] std::expected<int64_t, ControlError> ReadParamInt(JsonView params, StringView key, int64_t fallback, int64_t smallest, int64_t largest);

    /// The integer member @p key from @p smallest to @p largest, @p fallback when the member is absent; unlike ReadParamInt(), a `null` is refused
    [[nodiscard]] std::expected<size_t, ControlError> ReadParamCount(JsonView params, StringView key, size_t fallback, size_t smallest, size_t largest);

}  // namespace BECore
