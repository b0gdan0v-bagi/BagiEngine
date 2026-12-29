#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuTransport.h>
#include <chrono>
#include <cstdint>

namespace BECore {

    /// How a reply of the server of "My GPU machine" is read, by everything that asks it

    inline constexpr int kArtGenGpuStatusUnauthorized = 401;
    inline constexpr int kArtGenGpuStatusForbidden = 403;
    inline constexpr int kArtGenGpuStatusNotFound = 404;
    inline constexpr int kArtGenGpuStatusTimeout = 408;
    inline constexpr int kArtGenGpuStatusGone = 410;
    inline constexpr int kArtGenGpuStatusTooMany = 429;

    inline constexpr StringView kArtGenGpuNoOrdersText = "the server takes no art orders yet";
    inline constexpr StringView kArtGenGpuTokenRefusedText = "the server refused the token: sign in again";

    /// The wait after a request that did not work, doubled with each further one up to kArtGenGpuMaxRetry
    inline constexpr std::chrono::seconds kArtGenGpuFirstRetry{5};
    inline constexpr std::chrono::seconds kArtGenGpuMaxRetry{60};

    [[nodiscard]] bool IsArtGenGpuSuccess(int status);

    /// An answer that says nothing of what was asked: a redirect (never followed), a server in trouble or one that asks to wait
    [[nodiscard]] bool IsArtGenGpuTransient(int status);

    /// The server no longer has what was asked for
    [[nodiscard]] bool IsArtGenGpuLost(int status);

    /// What the server said, else its status
    [[nodiscard]] String ArtGenGpuSaid(const ArtGenGpuReply& reply);

    /// The waits between the tries of a request that does not work
    class ArtGenGpuBackoff {
    public:
        /// The wait after one more failure
        [[nodiscard]] std::chrono::seconds Next();

        /// The next failure is the first one again
        void Reset() {
            _failures = 0;
        }

    private:
        uint32_t _failures = 0;
    };

}  // namespace BECore
