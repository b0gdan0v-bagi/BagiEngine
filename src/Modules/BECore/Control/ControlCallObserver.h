#pragma once

#include <BECore/Types/Types.h>

namespace BECore {

    class ControlCall;

    /// Sees the calls of the control API as they run, whoever makes them, quiet ones too (`ControlService::SetCallObserver`). The journal keeps the params
    /// of a call only cut short; this reads them whole. Main thread
    class IControlCallObserver {
    public:
        virtual ~IControlCallObserver() = default;

        /// Before the handler of a call, a nested one too, that the gates let through
        virtual void OnCallStarted(const ControlCall& call) = 0;

        /// When a call is answered, before its reply is sent; @p error is the code of a failed one, empty for a success
        virtual void OnCallAnswered(const ControlCall& call, StringView error) = 0;
    };

}  // namespace BECore
