#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <Widgets/ParticleEditor/ParticlePresets.h>

namespace BECore {

    /**
     * @brief A preset file as the editor opens it: `<root><presets><preset name=".."><effect .../></preset></presets></root>`
     *
     * `ParticlePresets` reads the files by hand and takes only `preset` for an element of `presets`; the registration names it, so a save writes it.
     * No cooker: a cooked `.bin` would replace the XML that the library reads.
     */
    struct ParticlePresetsFile {
        BE_CLASS(ParticlePresetsFile)

        BE_REFLECT_FIELD Vector<ParticlePresetEntry> presets;
    };

    /// The reasons @p file must not be saved: a name that `ParticlePresets::IsValidName` refuses, or one that an earlier preset has. Empty when it may
    [[nodiscard]] Vector<String> CheckParticlePresetsFile(const ParticlePresetsFile& file);

    /// Whether the config @p name is one of the two preset files (the stems of `ParticlePresetOrigin`)
    [[nodiscard]] bool IsParticlePresetsConfig(PoolString name);

}  // namespace BECore
