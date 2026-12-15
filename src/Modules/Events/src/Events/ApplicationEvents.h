#pragma once

#include <Events/EventBase.h>

namespace BECore {
    namespace ApplicationEvents {

        struct QuitEvent : public EventBase<QuitEvent> {};
        struct ApplicationCleanUpEvent : public EventBase<ApplicationCleanUpEvent> {};
        /// An editor panel asks for the control API while it is off (the Generate panel's Start the service): the application starts the server
        /// on the default port, or on a free one when that is taken. Nothing when it runs already or the build has no control API
        struct StartControlServerRequestEvent : public EventBase<StartControlServerRequestEvent> {};
        /// The editor asks for its MCP server while it is off: the application starts it on the default port, or on a free one when that is taken.
        /// Nothing when it runs already; a warning in the Game run mode. Nothing in a build without the sockets
        struct StartMcpServerRequestEvent : public EventBase<StartMcpServerRequestEvent> {};
        /// The editor asks to end its MCP server: its issued tokens are dropped and its journal file is closed. Nothing when it is off
        struct StopMcpServerRequestEvent : public EventBase<StopMcpServerRequestEvent> {};

    }  // namespace ApplicationEvents
}  // namespace BECore
