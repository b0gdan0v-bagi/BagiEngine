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

    WorkspaceId FindConfiguredWorkspace(const EditorConfig& config, const WorkspaceCatalog& catalog) {
        if (const Optional<WorkspaceId> workspace = catalog.Find(config.workspace.ToStringView())) {
            return *workspace;
        }
        LOG_WARNING("EditorConfig: there is no workspace '{}'; a first start shows Scene", config.workspace.ToStringView());
        return EditorWorkspace::Scene;
    }

}  // namespace BECore
