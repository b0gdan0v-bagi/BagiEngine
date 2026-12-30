#include "ApplicationConfig.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <EASTL/algorithm.h>
#include <Generated/ApplicationConfig.gen.hpp>

namespace BECore {

    namespace {

        bool IsControlSetting(StringView path) {
            return path == ApplicationConfigFields::kControl || path == ApplicationConfigFields::kControlPort || path == ApplicationConfigFields::kManualClock ||
                   path == ApplicationConfigFields::kHeadless;
        }

        /// Replaces the control settings of @p load by those of the program's file, and warns of each a project's file set otherwise
        void TakeProgramControlSettings(const ConfigManager& configs, PoolString configName, ApplicationConfigLoad& load) {
            ApplicationConfigLoad program;
            if (const auto deserializer = OpenProgramConfig(configs, configName)) {
                program = LoadApplicationConfig(*deserializer);
            }

            const ApplicationConfig byDefault;
            const bool projects = IsProjectConfig(configs, configName);
            const auto take = [&](auto member, StringView name) {
                auto& value = load.config.*member;
                const auto& programs = program.config.*member;
                const bool unread = eastl::any_of(load.errors.begin(), load.errors.end(), [name](const DeserializeError& error) { return error.path == name; });
                if (projects && (unread || (value != programs && value != byDefault.*member))) {
                    load.warnings.push_back({.path = String(name), .errorMessage = String("the project's value is not taken: a project does not set the control settings")});
                }
                value = programs;
            };
            take(&ApplicationConfig::_control, ApplicationConfigFields::kControl);
            take(&ApplicationConfig::_controlPort, ApplicationConfigFields::kControlPort);
            take(&ApplicationConfig::_manualClock, ApplicationConfigFields::kManualClock);
            take(&ApplicationConfig::_headless, ApplicationConfigFields::kHeadless);

            eastl::erase_if(load.errors, [](const DeserializeError& error) { return IsControlSetting(error.path); });
            for (const DeserializeError& error : program.errors) {
                if (IsControlSetting(error.path)) {
                    load.errors.push_back(error);
                }
            }
        }

    }  // namespace

    ApplicationConfigLoad LoadApplicationConfig(IDeserializer& deserializer) {
        ApplicationConfigLoad load;
        load.found = true;
        deserializer.SetStrictValues(true);
        load.config.Deserialize(deserializer);
        deserializer.FinishLoad();
        load.errors = deserializer.GetErrors();
        load.warnings = deserializer.GetWarnings();
        CheckFramePacingSettings(load.config._framePacing, load.errors);
        return load;
    }

    ApplicationConfigLoad LoadApplicationConfig(const ConfigManager& configs, PoolString configName) {
        const auto deserializer = configs.CreateDeserializer(configName);
        ApplicationConfigLoad load = deserializer ? LoadApplicationConfig(*deserializer) : ApplicationConfigLoad{};
        // By the open project and not by the file that won: a project's file that does not load leaves no winner
        if (!configs.GetFileSystem().GetProjectFolder().Empty()) {
            TakeProgramControlSettings(configs, configName, load);
        }
        return load;
    }

    ApplicationConfigLoad LoadApplicationConfig(PoolString configName) {
        return LoadApplicationConfig(CoreManager::GetConfigManager(), configName);
    }

    ApplicationConfigLoad LoadApplicationConfig() {
        return LoadApplicationConfig("ApplicationConfig"_intern);
    }

}  // namespace BECore
