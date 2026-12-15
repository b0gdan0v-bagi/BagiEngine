#pragma once

#include <BECore/Renderer/MipChain.h>
#include <BECore/Types/Types.h>
#include <CoreSDL/ImageFile.h>
#include <cstdint>
#include <expected>

namespace BECore {

    /**
     * @brief The bytes of a cooked texture (CoreSDL/CookedTexture.h): @p image as level 0 and the levels of @p chain below it
     *
     * @p chain is built of the same picture, so the levels come from the engine's filter and not from the encoder's. @p sourceKey is
     * CookedSourceKey() of the file of the picture. Uses every core; any thread.
     */
    [[nodiscard]] std::expected<Vector<uint8_t>, String> EncodeCookedTexture(const RgbaImage& image, const MipChain& chain, StringView sourceKey);

}  // namespace BECore
