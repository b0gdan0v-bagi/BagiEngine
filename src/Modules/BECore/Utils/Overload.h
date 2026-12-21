#pragma once

namespace BECore {

    /// One callable out of several lambdas, for `std::visit`.
    template <class... Ts>
    struct Overload : Ts... {
        using Ts::operator()...;
    };

}  // namespace BECore
