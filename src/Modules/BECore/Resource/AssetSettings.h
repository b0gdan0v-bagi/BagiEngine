#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <cstdint>

namespace BECore {

    /// The child element `assets` of config/ApplicationConfig.xml: how ResourceManager loads in the background
    struct AssetSettings {
        BE_CLASS(AssetSettings)

        static constexpr uint32_t kDefaultUploadKBPerFrame = 8192;

        /// Kilobytes of decoded data ResourceManager::Update hands to the GPU in one frame; one load goes through whatever its size
        BE_REFLECT_FIELD uint32_t _uploadKBPerFrame = kDefaultUploadKBPerFrame;
    };

}  // namespace BECore
