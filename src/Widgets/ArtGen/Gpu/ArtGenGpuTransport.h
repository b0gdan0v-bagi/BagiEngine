#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/Todo/RequestFailure.h>
#include <Widgets/Todo/TodoLogin.h>
#include <cstdint>

namespace BECore {

    CORE_ENUM(ArtGenGpuMethod, uint8_t, Get, Post)

    /// Why a request has no answer of the server; None means it answered, whatever the status
    using ArtGenGpuFailure = RequestFailure;

    /// What the answer is, which sets how long it may be and how long it may take: JSON, or a file of an order
    CORE_ENUM(ArtGenGpuContent, uint8_t, Json, File)

    /// One request to the server. The address and the token travel in it, so a transport holds neither between calls
    struct ArtGenGpuRequest {
        /// The caller's own number for it; the reply carries it back
        uint32_t tag = 0;
        ArtGenGpuMethod method = ArtGenGpuMethod::Get;
        ArtGenGpuContent content = ArtGenGpuContent::Json;
        /// CheckArtGenGpuAddress()'s form
        String address;
        TodoSecret token;
        /// Starts with `/`, printable ASCII without a blank
        String path;
        /// Of a `Post`: JSON
        String body;
    };

    struct ArtGenGpuReply {
        uint32_t tag = 0;
        /// The HTTP status; 0 with a failure
        int status = 0;
        /// The bytes as they came
        String body;
        ArtGenGpuFailure failure = ArtGenGpuFailure::None;
        /// A sentence about a failure: never the token, never a text of the server
        String text;
    };

    /**
     * @brief How the editor reaches the server of "My GPU machine". Main thread only, nothing is called back: the owner polls TakeReply()
     *
     * One request is in flight at a time: the caller starts the next after it took the reply, or after Cancel(). The reply of a cancelled
     * request may still arrive (failure Cancelled) and is told from the next one's by its tag. A reply is in place before the main loop is
     * woken. The destructor cancels what is in flight.
     */
    class IArtGenGpuTransport {
    public:
        virtual ~IArtGenGpuTransport() = default;

        virtual void Start(ArtGenGpuRequest request) = 0;

        /// None while the request is on its way, and when nothing is asked
        [[nodiscard]] virtual Optional<ArtGenGpuReply> TakeReply() = 0;

        /// Ends the request in flight as soon as it can; a request not yet started is dropped
        virtual void Cancel() = 0;
    };

    /// HTTP on a thread of its own where the build has sockets (`BE_WITH_REMOTE_CONTROL`), else a transport that answers Offline
    [[nodiscard]] UniquePtr<IArtGenGpuTransport> MakeArtGenGpuTransport();

}  // namespace BECore
