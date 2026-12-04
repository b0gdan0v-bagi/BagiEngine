#pragma once

#include <BECore/Math/Vec2.h>
#include <BECore/Types/Types.h>
#include <BECore/Widgets/ContentReferences.h>

namespace BECore {

    class ConfigManager;

    /// What a check of content reads besides what it checks, and what it was asked to do
    struct ContentCheckSources {
        ContentReferenceSources references;
        /// The manager whose SceneConfig holds the scene; null: the file of a scene is not looked at
        const ConfigManager* configs = nullptr;
        /// The output size in pixels a canvas that has no layout is laid out for while its scene never drew; empty: there is none
        Optional<Vec2> fallbackOutput;
        /// Whether the form a save writes is cooked in memory too (DocumentCook.h)
        bool cook = false;
    };

}  // namespace BECore
