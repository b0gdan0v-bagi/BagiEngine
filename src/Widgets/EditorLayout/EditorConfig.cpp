#include "EditorConfig.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <Generated/EditorConfig.gen.hpp>

namespace BECore {

    namespace {

        constexpr auto kEditorConfigName = "EditorConfig"_intern;

    }  // namespace

    EditorConfig ReadEditorConfig() {
        EditorConfig config;
        const PoolString name = kEditorConfigName;
        if (const auto deserializer = CoreManager::GetConfigManager().CreateDeserializer(name)) {
            config.Deserialize(*deserializer);
            deserializer->FinishLoad();
            LogDeserializeErrors(name.ToStringView(), *deserializer);
        }
        return config;
    }

}  // namespace BECore
