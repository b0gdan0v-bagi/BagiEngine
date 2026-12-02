#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Value.h>
#include <bit>

namespace BECore {

    /// The value now, empty when it cannot be read: evaluating one that is no literal needs a context with an object at every level it reads (`Value::Get`). Allocates nothing
    template <ValueType T>
    [[nodiscard]] Optional<T> ReadTutorialValue(const Value<T>& value, const Context* context) {
        if (value.IsConst()) {
            return value.GetConst();
        }
        if (context == nullptr) {
            return {};
        }
        for (unsigned levels = value.Reads(); levels != 0; levels &= levels - 1) {
            if (context->Object(static_cast<LevelIndex>(std::countr_zero(levels))) == nullptr) {
                return {};
            }
        }
        return value.Evaluate(*context);
    }

}  // namespace BECore
