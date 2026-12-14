#pragma once

#include <BECore/Math/Color.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <cstdint>

namespace BECore {

    /// The child element `assets` of config/ApplicationConfig.xml: how assets load in the background
    struct AssetSettings {
        BE_CLASS(AssetSettings)

        static constexpr uint32_t kDefaultUploadKBPerFrame = 8192;

        /// Kilobytes of decoded data ResourceManager::Update hands to the GPU in one frame; one load goes through whatever its size
        BE_REFLECT_FIELD uint32_t _uploadKBPerFrame = kDefaultUploadKBPerFrame;

        /// What a sprite that loads in the background fills its box with until then (a child element `<placeholder r g b a/>`)
        BE_REFLECT_FIELD Color _placeholder{128, 128, 128, 48};
    };

}  // namespace BECore
