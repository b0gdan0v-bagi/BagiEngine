#pragma once

namespace BECore {

    /// One callable out of several lambdas, for `std::visit`.
    template <class... Ts>
    struct Overload : Ts... {
        using Ts::operator()...;
    };

    /// A struct of its own: not every compiler deduces the arguments of an alias template.
    template <class... Ts>
    struct [[deprecated("use Overload")]] overload : Ts... {
        using Ts::operator()...;
    };

}  // namespace BECore
