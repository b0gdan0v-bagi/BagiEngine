#include "HttpResponse.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        StringView ReasonPhrase(int status) {
            switch (status) {
                case HttpStatus::kOk:
                    return "OK";
                case HttpStatus::kAccepted:
                    return "Accepted";
                case HttpStatus::kUnauthorized:
                    return "Unauthorized";
                case HttpStatus::kForbidden:
                    return "Forbidden";
                case HttpStatus::kNotFound:
                    return "Not Found";
                case HttpStatus::kMethodNotAllowed:
                    return "Method Not Allowed";
                case HttpStatus::kRequestTimeout:
                    return "Request Timeout";
                case HttpStatus::kLengthRequired:
                    return "Length Required";
                case HttpStatus::kContentTooLarge:
                    return "Content Too Large";
                case HttpStatus::kUpgradeRequired:
                    return "Upgrade Required";
                case HttpStatus::kHeadersTooLarge:
                    return "Request Header Fields Too Large";
                case HttpStatus::kInternalError:
                    return "Internal Server Error";
                case HttpStatus::kNotImplemented:
                    return "Not Implemented";
                case HttpStatus::kServiceUnavailable:
                    return "Service Unavailable";
                default:
                    return "Bad Request";
            }
        }

        bool HasLineBreak(StringView text) {
            return text.find_first_of("\r\n") != StringView::npos;
        }

        constexpr StringView kCacheControl = "Cache-Control";

    }  // namespace

    HttpResponse MakeErrorResponse(const HttpError& error) {
        HttpResponse response;
        response.status = error.status;
        response.headers.push_back({"Content-Type", "text/plain"});
        if (error.status == HttpStatus::kUnauthorized) {
            response.headers.push_back({"WWW-Authenticate", "Bearer"});
        } else if (error.status == HttpStatus::kMethodNotAllowed) {
            response.headers.push_back({"Allow", String(error.allow.data(), error.allow.size())});
        }
        response.body = error.message;
        return response;
    }

    String BuildHttpResponseHead(const HttpResponse& response) {
        const uint64_t length = response.file ? response.file->size : response.body.size();
        const bool ownCacheControl = std::any_of(response.headers.begin(), response.headers.end(), [](const HttpHeader& header) { return AsciiText::EqualsIgnoreCase(header.name, kCacheControl); });
        String text =
            Format("HTTP/1.1 {} {}\r\nConnection: close\r\n{}Content-Length: {}\r\n", response.status, ReasonPhrase(response.status), ownCacheControl ? "" : "Cache-Control: no-store\r\n", length);
        for (const HttpHeader& header : response.headers) {
            if (HasLineBreak(header.name) || HasLineBreak(header.value)) {
                continue;
            }
            text.append(header.name);
            text.append(": ");
            text.append(header.value);
            text.append("\r\n");
        }
        text.append("\r\n");
        return text;
    }

    String BuildHttpResponse(const HttpResponse& response) {
        String text = BuildHttpResponseHead(response);
        if (!response.file) {
            text.append(response.body);
        }
        return text;
    }

}  // namespace BECore
