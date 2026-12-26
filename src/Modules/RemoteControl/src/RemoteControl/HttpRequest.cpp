#include "HttpRequest.h"

#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>

namespace BECore {

    namespace {

        constexpr StringView kLineEnd = "\r\n";
        constexpr StringView kHeadEnd = "\r\n\r\n";
        constexpr StringView kVersion = "HTTP/1.1";
        constexpr StringView kPost = "POST";
        constexpr StringView kGet = "GET";
        constexpr StringView kHead = "HEAD";
        constexpr StringView kPageMethods = "GET, HEAD";
        constexpr StringView kBearerPrefix = "Bearer ";

        /// What a method or a header name may hold besides letters and digits (RFC 9110, "tchar")
        constexpr StringView kTokenSymbols = "!#$%&'*+-.^_`|~";

        namespace HeaderNames {
            constexpr StringView kHost = "host";
            constexpr StringView kOrigin = "origin";
            constexpr StringView kAuthorization = "authorization";
            constexpr StringView kContentLength = "content-length";
            constexpr StringView kContentType = "content-type";
            constexpr StringView kTransferEncoding = "transfer-encoding";
        }  // namespace HeaderNames

        /// The headers the server acts on: a second one would leave open which of the two counts
        constexpr Array<StringView, 6> kSingleHeaders = {HeaderNames::kHost,          HeaderNames::kOrigin,      HeaderNames::kAuthorization,
                                                         HeaderNames::kContentLength, HeaderNames::kContentType, HeaderNames::kTransferEncoding};

        HttpError MakeError(int status, String message) {
            return HttpError{status, std::move(message)};
        }

        bool IsTokenText(StringView text) {
            return !text.empty() &&
                   std::all_of(text.begin(), text.end(), [](char letter) { return AsciiText::IsAlpha(letter) || AsciiText::IsDigit(letter) || kTokenSymbols.find(letter) != StringView::npos; });
        }

        bool IsVisibleText(StringView text) {
            return !text.empty() && std::all_of(text.begin(), text.end(), [](char letter) { return letter >= '!' && letter <= '~'; });
        }

        /// A tab, a space, a visible character or a byte over 0x7F: no control character
        bool IsValueCharacter(char letter) {
            const auto byte = static_cast<uint8_t>(letter);
            return letter == '\t' || (byte >= ' ' && byte != 0x7F);
        }

        /// The number of a `Content-Length`; nullopt for anything but digits
        Optional<size_t> ParseContentLength(StringView text) {
            if (text.empty() || !std::all_of(text.begin(), text.end(), AsciiText::IsDigit)) {
                return std::nullopt;
            }
            // Only digits are left, so a failure is a number that does not fit: it is over every limit
            return StringUtils::ParseNumber<size_t>(text).value_or(std::numeric_limits<size_t>::max());
        }

        Optional<HttpError> ParseRequestLine(StringView line, HttpRequest& request) {
            const size_t first = line.find(' ');
            const size_t second = first == StringView::npos ? StringView::npos : line.find(' ', first + 1);
            if (second == StringView::npos) {
                return MakeError(HttpStatus::kBadRequest, "the request line is not 'METHOD target HTTP/1.1'");
            }
            const StringView method = line.substr(0, first);
            const StringView target = line.substr(first + 1, second - first - 1);
            if (!IsTokenText(method) || !IsVisibleText(target) || line.substr(second + 1) != kVersion) {
                return MakeError(HttpStatus::kBadRequest, "the request line is not 'METHOD target HTTP/1.1'");
            }
            request.method.assign(method.data(), method.size());
            request.target.assign(target.data(), target.size());
            return std::nullopt;
        }

        Optional<HttpError> ParseHeaderLine(StringView line, HttpRequest& request) {
            const size_t colon = line.find(':');
            // A blank before the colon or at the start (a folded line) is no token
            if (colon == StringView::npos || !IsTokenText(line.substr(0, colon))) {
                return MakeError(HttpStatus::kBadRequest, "a header line has no name or no colon");
            }
            const StringView value = AsciiText::TrimBlanks(line.substr(colon + 1));
            if (!std::all_of(value.begin(), value.end(), IsValueCharacter)) {
                return MakeError(HttpStatus::kBadRequest, "a header has a control character");
            }
            String name = AsciiText::ToLowerString(line.substr(0, colon));
            if (std::find(kSingleHeaders.begin(), kSingleHeaders.end(), StringView(name)) != kSingleHeaders.end() && request.FindHeader(name) != nullptr) {
                return MakeError(HttpStatus::kBadRequest, Format("the header '{}' is repeated", name));
            }
            request.headers.push_back(HttpHeader{std::move(name), String(value.data(), value.size())});
            return std::nullopt;
        }

        /// The part of CheckLocalRequest() after the `Host`, for a browser that reads files
        Optional<HttpError> CheckPageRequest(const HttpRequest& request) {
            if (const String* origin = request.FindHeader(HeaderNames::kOrigin); origin != nullptr && !IsLoopbackOrigin(*origin)) {
                return MakeError(HttpStatus::kForbidden, "the Origin header does not name a page of this machine");
            }
            if (StringView(request.method) != kGet && StringView(request.method) != kHead) {
                return HttpError{HttpStatus::kMethodNotAllowed, "only GET and HEAD are served", kPageMethods};
            }
            if (request.contentLength.value_or(0) != 0) {
                return MakeError(HttpStatus::kContentTooLarge, "a request of this server has no body");
            }
            return std::nullopt;
        }

    }  // namespace

    const String* HttpRequest::FindHeader(StringView lowerName) const {
        for (const HttpHeader& header : headers) {
            if (StringView(header.name) == lowerName) {
                return &header.value;
            }
        }
        return nullptr;
    }

    std::expected<HttpRequest, HttpError> ParseHttpRequestHead(StringView head) {
        if (head.size() > kMaxHttpHeadBytes) {
            return std::unexpected(MakeError(HttpStatus::kHeadersTooLarge, "the request head is too long"));
        }
        if (!head.ends_with(kHeadEnd)) {
            return std::unexpected(MakeError(HttpStatus::kBadRequest, "the request head does not end with an empty line"));
        }

        HttpRequest request;
        // Without the empty line, so every line that is left ends in CR LF; a CR or an LF alone stays in its line and is refused there
        StringView lines = head.substr(0, head.size() - kLineEnd.size());
        bool requestLine = true;
        while (!lines.empty()) {
            const size_t end = lines.find(kLineEnd);
            const StringView line = lines.substr(0, end);
            lines.remove_prefix(end + kLineEnd.size());
            if (auto error = requestLine ? ParseRequestLine(line, request) : ParseHeaderLine(line, request)) {
                return std::unexpected(std::move(*error));
            }
            requestLine = false;
        }

        if (request.FindHeader(HeaderNames::kTransferEncoding) != nullptr) {
            return std::unexpected(MakeError(HttpStatus::kNotImplemented, "a Transfer-Encoding is not supported: send a Content-Length"));
        }
        if (const String* length = request.FindHeader(HeaderNames::kContentLength)) {
            request.contentLength = ParseContentLength(*length);
            if (!request.contentLength) {
                return std::unexpected(MakeError(HttpStatus::kBadRequest, "the Content-Length is not a number"));
            }
        }
        return request;
    }

    StringView GetBearerToken(const HttpRequest& request) {
        const String* value = request.FindHeader(HeaderNames::kAuthorization);
        if (value == nullptr || !AsciiText::StartsWithIgnoreCase(*value, kBearerPrefix)) {
            return {};
        }
        return AsciiText::TrimBlanks(StringView(*value).substr(kBearerPrefix.size()));
    }

    bool IsSameSecret(StringView given, StringView secret) {
        const auto bytes = [](StringView text) { return Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()); };
        return !secret.empty() && ConstantTimeEquals(bytes(given), bytes(secret));
    }

    Optional<HttpError> CheckLocalRequest(const HttpRequest& request, const HttpLocalPolicy& policy) {
        const String* host = request.FindHeader(HeaderNames::kHost);
        if (host == nullptr) {
            return MakeError(HttpStatus::kBadRequest, "the Host header is missing");
        }
        if (!IsLoopbackAuthority(*host)) {
            // Not quoted: a client that glued its lines together has its token in here, and refusals are logged
            return MakeError(HttpStatus::kForbidden, "the Host header does not name this machine");
        }
        if (policy.kind == HttpPolicyKind::Pages) {
            return CheckPageRequest(request);
        }
        if (request.FindHeader(HeaderNames::kOrigin) != nullptr) {
            return MakeError(HttpStatus::kForbidden, "a request with an Origin header comes from a web page, which this server does not serve");
        }
        const StringView token = GetBearerToken(request);
        if (token.empty() || !policy.acceptsToken || !policy.acceptsToken(token)) {
            return MakeError(HttpStatus::kUnauthorized, "a bearer token of this server is required");
        }
        if (request.target != policy.path) {
            return MakeError(HttpStatus::kNotFound, "there is nothing at this path");
        }
        if (StringView(request.method) != kPost) {
            return MakeError(HttpStatus::kMethodNotAllowed, "only POST is served");
        }
        if (!request.contentLength) {
            return MakeError(HttpStatus::kLengthRequired, "a Content-Length is required");
        }
        if (*request.contentLength > kMaxHttpBodyBytes) {
            return MakeError(HttpStatus::kContentTooLarge, "the body is too long");
        }
        return std::nullopt;
    }

    HttpReadState HttpRequestReader::Feed(Span<const uint8_t> bytes) {
        if (_state != HttpReadState::NeedMore) {
            return _state;
        }
        if (!_headDone) {
            bytes = bytes.subspan(FeedHead(bytes));
        }
        if (_state == HttpReadState::NeedMore && _headDone) {
            FeedBody(bytes);
        }
        return _state;
    }

    size_t HttpRequestReader::FeedHead(Span<const uint8_t> bytes) {
        const size_t before = _head.size();
        const size_t taken = std::min(bytes.size(), kMaxHttpHeadBytes - before);
        if (taken != 0) {
            _head.append(reinterpret_cast<const char*>(bytes.data()), taken);
        }

        // The empty line may lie across two reads
        const size_t overlap = kHeadEnd.size() - 1;
        const size_t end = StringView(_head).find(kHeadEnd, before > overlap ? before - overlap : 0);
        if (end == StringView::npos) {
            if (_head.size() >= kMaxHttpHeadBytes) {
                Refuse(MakeError(HttpStatus::kHeadersTooLarge, "the request head is too long"));
            }
            return taken;
        }

        const size_t headSize = end + kHeadEnd.size();
        auto request = ParseHttpRequestHead(StringView(_head).substr(0, headSize));
        if (!request) {
            Refuse(std::move(request.error()));
        } else if (auto refusal = CheckLocalRequest(*request, _policy)) {
            Refuse(std::move(*refusal));
        } else {
            _request = std::move(*request);
            _request.body.reserve(_request.contentLength.value_or(0));
            _headDone = true;
        }
        return headSize - before;
    }

    void HttpRequestReader::FeedBody(Span<const uint8_t> bytes) {
        const size_t length = _request.contentLength.value_or(0);
        const size_t taken = std::min(bytes.size(), length - _request.body.size());
        if (taken != 0) {
            _request.body.append(reinterpret_cast<const char*>(bytes.data()), taken);
        }
        if (_request.body.size() == length) {
            _state = HttpReadState::Complete;
        }
    }

    void HttpRequestReader::Refuse(HttpError error) {
        _error = std::move(error);
        _state = HttpReadState::Refused;
    }

}  // namespace BECore
