#include "EditorConfig.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/OpenDeserializer.h>
#include <Generated/EditorConfig.gen.hpp>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/EditorLayout/LayoutStore.h>

namespace BECore {

    namespace {

        constexpr auto kEditorConfigName = "EditorConfig"_intern;
        constexpr StringView kProductFoldersName = "apps";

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

    Path EditorLayoutDirectory(const EditorConfig& config) {
        Path directory = EditorUserDirectory();
        if (directory.Empty() || config.layoutFolder.empty()) {
            return directory;
        }
        if (!IsValidLayoutName(config.layoutFolder)) {
            LOG_WARNING("EditorConfig: '{}' is no name for a layout folder; the shared one is used", config.layoutFolder);
            return directory;
        }
        return directory / kProductFoldersName / config.layoutFolder;
    }

    WorkspaceId FindConfiguredWorkspace(const EditorConfig& config, const WorkspaceCatalog& catalog) {
        if (const Optional<WorkspaceId> workspace = catalog.Find(config.workspace.ToStringView())) {
            return *workspace;
        }
        LOG_WARNING("EditorConfig: there is no workspace '{}'; a first start shows Scene", config.workspace.ToStringView());
        return EditorWorkspace::Scene;
    }

}  // namespace BECore
