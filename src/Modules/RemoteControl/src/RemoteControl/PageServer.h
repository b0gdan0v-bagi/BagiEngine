#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/Types/Types.h>
#include <RemoteControl/HttpServer.h>
#include <cstdint>
#include <expected>

namespace BECore {

    namespace RemoteControlErrors {
        inline constexpr StringView kNoFolder = "no_folder";
    }  // namespace RemoteControlErrors

    /// The file a request target names, as a path below the served folder with `/` between the names; `/` is `index.html` and
    /// the query is dropped. Each segment is percent-decoded on its own, and nullopt is for a target that could name something
    /// else than what it spells: a bad escape, an empty segment, `.`, `..`, or a `/`, a backslash or a NUL after decoding
    [[nodiscard]] Optional<String> PagePathOfTarget(StringView target);

    /**
     * @brief Serves the files of one folder to the browsers of this machine: `GET` and `HEAD` on 127.0.0.1, so that a page can
     * be tried before it is put on a host.
     *
     * Requests are admitted by the Pages policy (HttpRequest.h); nothing above the folder is served, a link in it that leads
     * out included. The folder is read at each request, so a file written again is served as it is now. Start() and Stop()
     * belong to one thread.
     */
    class PageServer {
    public:
        PageServer();

        PageServer(const PageServer&) = delete;
        PageServer& operator=(const PageServer&) = delete;

        /// Serves @p folder on @p port of 127.0.0.1 (0 picks a free port) and returns the port in use. The error is a message for the log
        [[nodiscard]] std::expected<uint16_t, ControlError> Start(StringView folder, uint16_t port);

        /// Cuts the downloads under way and joins the threads. Safe to call twice and when never started
        void Stop() {
            _server.Stop();
        }

        [[nodiscard]] bool IsRunning() const {
            return _server.IsRunning();
        }

        /// The port in use; 0 when the server is not running
        [[nodiscard]] uint16_t GetPort() const {
            return _server.GetPort();
        }

    private:
        [[nodiscard]] HttpResponse Answer(const HttpRequest& request) const;

        /// The canonical form of the folder; written only while no thread of the server runs
        String _root;
        /// Last: its threads read the rest until it is destroyed
        HttpServer _server;
    };

}  // namespace BECore
