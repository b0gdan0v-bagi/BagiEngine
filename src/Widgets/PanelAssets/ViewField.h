#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    /// Writes a field of a panel's view only when it differs, and says whether it did: a model that reads the same state again every
    /// frame changes nothing and allocates nothing
    inline bool SetIfChanged(String& field, StringView value) {
        if (StringView(field) == value) {
            return false;
        }
        field.assign(value.data(), value.size());
        return true;
    }

    /// The same for a plain value. A `String` is left to the overload above, which takes it as a view instead of a copy
    template <typename T>
    requires(!std::is_same_v<T, String>) bool SetIfChanged(T& field, std::type_identity_t<T> value) {
        if (field == value) {
            return false;
        }
        field = value;
        return true;
    }

}  // namespace BECore
