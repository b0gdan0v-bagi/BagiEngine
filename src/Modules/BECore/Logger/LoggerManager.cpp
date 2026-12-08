#include "LoggerManager.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/ConsoleSink.h>
#include <BECore/Logger/LogTime.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Generated/LoggerManager.gen.hpp>

namespace BECore {

    void LoggerManager::Initialize() {
        if (_initialized) {
            return;
        }

        // Before any sink: the first zone lookup of a process allocates, and a sink that writes a line must not be the one to pay for it
        InitLogClock();

        if (_sinks.empty()) {
            LOG_WARNING("LoggerConfig yields no sinks, falling back to a ConsoleSink");
            _sinks.push_back(BECore::New<ConsoleSink>());
        }

        ConnectByPriority(_sinks);

        _initialized = true;
    }

}  // namespace BECore
