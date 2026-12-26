#pragma once

#include <BECore/Types/Types.h>
#include <Events/EventBase.h>

namespace BECore {
    namespace ApplicationEvents {

        struct QuitEvent : public EventBase<QuitEvent> {};
        struct ApplicationCleanUpEvent : public EventBase<ApplicationCleanUpEvent> {};
        /// An editor panel asks for the control API while it is off (the Generate panel's Start the service): the application starts the server
        /// on the default port, or on a free one when that is taken. Nothing when it runs already or the build has no control API
        struct StartControlServerRequestEvent : public EventBase<StartControlServerRequestEvent> {};
        /// The editor asks for its MCP server while it is off: the application starts it on the default port, or on a free one when that is taken.
        /// Nothing when it runs already; a warning in the Play run mode. Nothing in a build without the sockets
        struct StartMcpServerRequestEvent : public EventBase<StartMcpServerRequestEvent> {};
        /// The editor asks to end its MCP server: its issued tokens are dropped and its journal file is closed. Nothing when it is off
        struct StopMcpServerRequestEvent : public EventBase<StopMcpServerRequestEvent> {};
        /// The editor asks to end itself: to quit, or with `relaunch` to start again, for the project in `projectFolder` or, when that is empty, the one it
        /// has. The application does it once the control call that asked has been answered
        struct EndEditorRequestEvent : public EventBase<EndEditorRequestEvent> {
            explicit EndEditorRequestEvent(bool relaunch, String projectFolder = {}) : relaunch(relaunch), projectFolder(std::move(projectFolder)) {}

            bool relaunch;
            String projectFolder;
        };

    }  // namespace ApplicationEvents
}  // namespace BECore
