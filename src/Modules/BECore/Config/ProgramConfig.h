#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Types/Types.h>

namespace BECore {

    class ConfigManager;

    /// Whether the open project, which may come from somebody else, has a file of the config @p name, one that does not load too
    [[nodiscard]] bool IsProjectConfig(const ConfigManager& configs, PoolString name);

    /// The config @p name as the program ships it, for a setting a project must not choose: `<name>.xml`, else `<name>.bin`, of the highest
    /// `config` layer outside the open project. Null when no such layer has it or it does not load (a warning)
    [[nodiscard]] UniquePtr<IDeserializer> OpenProgramConfig(const ConfigManager& configs, PoolString name);

}  // namespace BECore
