#pragma once

#include <BECore/File/File.h>
#include <BECore/Types/Types.h>
#include <cstdint>

namespace BECore {

    /// The HTTP statuses the servers of this module answer with
    namespace HttpStatus {
        inline constexpr int kOk = 200;
        inline constexpr int kAccepted = 202;
        inline constexpr int kBadRequest = 400;
        inline constexpr int kUnauthorized = 401;
        inline constexpr int kForbidden = 403;
        inline constexpr int kNotFound = 404;
        inline constexpr int kMethodNotAllowed = 405;
        inline constexpr int kRequestTimeout = 408;
        inline constexpr int kLengthRequired = 411;
        inline constexpr int kContentTooLarge = 413;
        inline constexpr int kUpgradeRequired = 426;
        inline constexpr int kHeadersTooLarge = 431;
        inline constexpr int kInternalError = 500;
        inline constexpr int kNotImplemented = 501;
        inline constexpr int kServiceUnavailable = 503;
    }  // namespace HttpStatus

    struct HttpHeader {
        String name;
        String value;
    };

    /// A body that is a file of this machine, so that a large one is never held in memory
    struct HttpFileBody {
        /// Open for reading, at its start
        File file;
        /// The bytes announced and sent. A file that turns out shorter ends the connection, so the client sees the answer cut
        uint64_t size = 0;
    };

    struct HttpResponse {
        int status = HttpStatus::kOk;
        /// Besides `Content-Length` and `Connection`, which the writer adds, and `Cache-Control: no-store`, which it adds when
        /// none is here. A name or a value holds no CR or LF: the writer leaves such a header out, so a text of the peer cannot
        /// start a header or a body of its own
        Vector<HttpHeader> headers;
        String body;
        /// When set, the body is the file and @c body is not sent
        Optional<HttpFileBody> file;
    };

    /// Why a request is refused: the status to answer with and a line for the person who sees it. The line never repeats a token
    struct HttpError {
        int status = HttpStatus::kBadRequest;
        String message;
        /// What the `Allow` header of a 405 names
        StringView allow = "POST";
    };

    /// The answer to a refused request: the message as `text/plain`, with what the status requires (`WWW-Authenticate` of a 401,
    /// `Allow` of a 405)
    [[nodiscard]] HttpResponse MakeErrorResponse(const HttpError& error);

    /// The status line and the headers of @p response up to and with the empty line. It closes the connection: the server takes
    /// one request per connection
    [[nodiscard]] String BuildHttpResponseHead(const HttpResponse& response);

    /// BuildHttpResponseHead() and the body; only the head for a body that is a file
    [[nodiscard]] String BuildHttpResponse(const HttpResponse& response);

}  // namespace BECore
