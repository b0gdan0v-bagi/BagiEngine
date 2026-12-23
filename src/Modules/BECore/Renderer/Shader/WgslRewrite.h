#pragma once

#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

namespace BECore {

    // What `slangc` writes into a module and a WebGPU device would not take as meant, put right by the cook

    /**
     * @brief @p wgsl with the locations of its vertex inputs set to @p locations, given in the order the entry point declares the inputs
     *
     * The other forms take a location from `[[vk::location]]`; `slangc` numbers a WGSL input after the index of its semantic instead, so
     * `TEXCOORD0` behind `COLOR0` or `NORMAL` lands elsewhere than the layout of a pipeline puts it. An error when the vertex entry of
     * @p wgsl has another count of inputs with a location.
     */
    [[nodiscard]] std::expected<String, String> SetWgslVertexLocations(StringView wgsl, Span<const uint32_t> locations);

    /**
     * @brief @p wgsl without the `@interpolate` of members that are neither a location nor a built-in
     *
     * A fragment entry that hands its input struct on gets a plain copy of that struct, on which `slangc` leaves the `@interpolate` of a
     * `nointerpolation` member; WGSL refuses the module.
     */
    [[nodiscard]] String DropWgslStrayInterpolation(StringView wgsl);

}  // namespace BECore
