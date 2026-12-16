#include "ParticlePresetsFile.h"

#include <BECore/Cook/EditableConfigs.h>
#include <Generated/ParticlePresetsFile.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kEngineStem = "ParticlePresets";
        constexpr StringView kGameStem = "GameParticlePresets";

        const EditableConfig<ParticlePresetsFile> kEnginePresets{{.stem = kEngineStem, .listElements = {{"presets", "preset"}}}};
        const EditableConfig<ParticlePresetsFile> kGamePresets{{.stem = kGameStem, .listElements = {{"presets", "preset"}}}};
        const ConfigCheck<ParticlePresetsFile> kPresetsCheck{&CheckParticlePresetsFile};

    }  // namespace

    Vector<String> CheckParticlePresetsFile(const ParticlePresetsFile& file) {
        Vector<String> reasons;
        for (size_t i = 0; i < file.presets.size(); ++i) {
            const StringView name(file.presets[i].name.data(), file.presets[i].name.size());
            if (!ParticlePresets::IsValidName(name)) {
                reasons.push_back(Format("presets[{}].name '{}' is not a preset name: 1 to {} letters, digits, spaces, '_' or '-', no space at either end", i, name, ParticlePresets::kMaxNameBytes));
                continue;
            }
            for (size_t earlier = 0; earlier < i; ++earlier) {
                if (StringView(file.presets[earlier].name.data(), file.presets[earlier].name.size()) == name) {
                    reasons.push_back(Format("presets[{}].name '{}' repeats presets[{}]", i, name, earlier));
                    break;
                }
            }
        }
        return reasons;
    }

    bool IsParticlePresetsConfig(PoolString name) {
        const StringView text = name.ToStringView();
        return text == kEngineStem || text == kGameStem;
    }

}  // namespace BECore
