#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Events/EventBase.h>
#include <cstdint>

namespace BECore::ConfigEvents {

    CORE_ENUM(ConfigChangeCause, uint8_t,
              Saved,     ///< SaveConfig wrote the file
              Reloaded,  ///< the file was read again: ReloadConfig, or a change on disk
              Edited,    ///< the cached document was changed in place (NotifyConfigChanged)
              Added)     ///< a config the manager had not loaded was made or fixed on disk

    /// The cached document of a config changed or appeared: the file was edited or made on disk, or SaveConfig / ReloadConfig / NotifyConfigChanged ran. An XmlNode taken before is stale.
    /// Emitted on the main thread, never while ConfigManager holds a lock
    struct ConfigChangedEvent : public EventBase<ConfigChangedEvent> {
        PoolString name;  ///< the config's name (file stem)
        ConfigChangeCause cause;

        explicit ConfigChangedEvent(PoolString value, ConfigChangeCause why = ConfigChangeCause::Edited) : name(value), cause(why) {}
    };

    /// A change on disk could not be used and no ConfigChangedEvent follows. The file of a loaded config does not parse, is gone or unreadable: the old document is
    /// kept. A new file cannot be loaded: the config stays absent. Emitted on the main thread, never while ConfigManager holds a lock. A ReloadConfig call by hand does not emit it: it returns false
    struct ConfigReloadFailedEvent : public EventBase<ConfigReloadFailedEvent> {
        PoolString name;  ///< the config's name (file stem)
        String reason;    ///< one short line for a panel's error banner; a String so the pool does not grow with it

        ConfigReloadFailedEvent(PoolString value, String text) : name(value), reason(std::move(text)) {}
    };

}  // namespace BECore::ConfigEvents
