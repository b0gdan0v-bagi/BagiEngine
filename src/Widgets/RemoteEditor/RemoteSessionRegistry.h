#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/EditorLayout/SingleRegistry.h>

namespace BECore {

    class RemoteSession;
    class RemoteSessionRegistry;

    /// The registration of a session (RegistrationHandle in EditorLayout/SingleRegistry.h)
    using RemoteSessionHandle = RegistrationHandle<RemoteSessionRegistry>;

    /**
     * @brief The one link of the editor to another program, found by the panels that show it
     *
     * `RemoteSessionWidget` registers its session for its lifetime. A panel asks in each call and keeps no pointer. Main thread only, so it takes no lock
     */
    class RemoteSessionRegistry : public SingleRegistry<RemoteSessionRegistry, RemoteSession> {
    public:
        static constexpr StringView kReplacedWarning = "[RemoteSession] a session is registered again, the new one replaces the old one";

        RemoteSessionRegistry() = default;

        /// The registered session while it is in remote mode (any state but `Detached`), else null. While there is one, the panels of the scene
        /// leave the scene of this process alone
        [[nodiscard]] RemoteSession* GetRemote() const;

        /// True for the first caller only: the program's `--attach` is for its start, not for the widgets a later mode switch makes
        [[nodiscard]] bool TakeStartAttach();

    private:
        bool _startAttachTaken = false;
    };

}  // namespace BECore
