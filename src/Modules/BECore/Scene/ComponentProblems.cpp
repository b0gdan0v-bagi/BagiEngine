#include "ComponentProblems.h"

#include <BECore/Math/NumberUtils.h>

namespace BECore {

    void ComponentProblems::RequireNotNegative(float value, StringView field, StringView what) {
        if (!IsFiniteAndNotNegative(value)) {
            Add(ContentSeverity::Error, field, "{} must be a number from 0 up"_format(what));
        }
    }

    void ComponentProblems::RequirePositive(float value, StringView field, StringView what) {
        if (!IsFiniteAndPositive(value)) {
            Add(ContentSeverity::Error, field, "{} must be a number above 0"_format(what));
        }
    }

}  // namespace BECore
