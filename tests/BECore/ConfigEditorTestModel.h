#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <Widgets/ConfigEditor/ConfigEditorPanelModel.h>

namespace BECore::Tests {

    /// The Config Editor's model on the manager a test names: the widget keeps its models private, so an asset hosted by a real widget would
    /// otherwise work on CoreManager's configs, the engine's own files
    class ConfigEditorTestModel : public ConfigEditorPanelModel {
        BE_CLASS(ConfigEditorTestModel)
    public:
        ConfigEditorTestModel() {
            UseConfigManager(manager);
            live = this;
        }

        ~ConfigEditorTestModel() override {
            if (live == this) {
                live = nullptr;
            }
        }

        inline static ConfigManager* manager = nullptr;
        /// The model made last, while it is alive: a test steps its history
        inline static ConfigEditorTestModel* live = nullptr;
    };

}  // namespace BECore::Tests
