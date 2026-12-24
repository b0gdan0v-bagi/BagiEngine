#pragma once

#include <BECore/Math/Quat.h>
#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Scripting/ScriptValue.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    /**
     * @brief The turn that a script means by @p value, in degrees: a number is a turn about Z, a `Vec3` the three angles of `Quat::FromEuler`
     *
     * None for a value of another kind (a `Quat` too); a number that is not finite, or past what a float holds, is refused.
     */
    [[nodiscard]] std::expected<Optional<Quat>, LeafRefusal> ReadScriptTurn(const ScriptValue& value);

}  // namespace BECore
