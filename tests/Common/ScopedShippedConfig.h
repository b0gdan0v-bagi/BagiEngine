#pragma once

#include <BECore/Config/ConfigManager.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Types/Types.h>
#include <Common/EngineEnvironment.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// Makes `CoreManager`'s config manager one over the config folder @p folder, for as long as the object lives
    class ScopedShippedConfig {
    public:
        explicit ScopedShippedConfig(const Path& folder) {
            EXPECT_TRUE(_files.Mount(MountPoints::config, folder));
            UniquePtr<ConfigManager> manager = MakeUnique<ConfigManager>(_files);
            manager->Initialize();
            _original = EngineEnvironment::UseConfigManager(std::move(manager));
        }

        ~ScopedShippedConfig() {
            const UniquePtr<ConfigManager> mine = EngineEnvironment::UseConfigManager(std::move(_original));
        }

        ScopedShippedConfig(const ScopedShippedConfig&) = delete;
        ScopedShippedConfig& operator=(const ScopedShippedConfig&) = delete;

    private:
        FileSystem _files;
        UniquePtr<ConfigManager> _original;
    };

}  // namespace BECore::Tests
