#pragma once

namespace BECore::Ser {

    /// For a header that declares a specialization of its own and needs nothing else of DataAccessor.h, which says what the template means
    template <typename T, typename = void>
    struct DataAccessor;

}  // namespace BECore::Ser
