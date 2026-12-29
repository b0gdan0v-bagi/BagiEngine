#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>

#if BE_WITH_REMOTE_CONTROL
#include <RemoteControl/HttpClient.h>
#endif

namespace BECore {

    /// Why a request of an editor service has no answer; None means the service answered, whatever the status
    CORE_ENUM(RequestFailure, uint8_t, None, Offline, Cancelled, Protocol)

#if BE_WITH_REMOTE_CONTROL
    /// A server that cannot be reached is Offline; an answer that cannot be used is Protocol
    [[nodiscard]] inline RequestFailure ToRequestFailure(HttpClientErrorKind kind) {
        switch (kind) {
            case HttpClientErrorKind::Connect:
            case HttpClientErrorKind::Tls:
            case HttpClientErrorKind::Timeout:
                return RequestFailure::Offline;
            case HttpClientErrorKind::Cancelled:
                return RequestFailure::Cancelled;
            case HttpClientErrorKind::Url:
            case HttpClientErrorKind::Protocol:
            case HttpClientErrorKind::TooLarge:
                break;
        }
        return RequestFailure::Protocol;
    }
#endif

}  // namespace BECore
