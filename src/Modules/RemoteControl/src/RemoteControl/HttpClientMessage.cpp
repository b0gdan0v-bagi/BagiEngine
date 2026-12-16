#include "HttpClientMessage.h"

#include <BECore/Utils/AsciiText.h>
#include <RemoteControl/WebSocketHandshake.h>

namespace BECore {

    namespace {

        constexpr StringView kLineEnd = "\r\n";
        constexpr StringView kHeadEnd = "\r\n\r\n";
        constexpr StringView kGet = "GET";
        constexpr StringView kPost = "POST";
        constexpr StringView kUserAgent = "BagiEngine";
        constexpr StringView kStatusLinePrefix = "HTTP/1.";

        /// What a header name may hold besides letters and digits (RFC 9110, "tchar")
        constexpr StringView kTokenSymbols = "!#$%&'*+-.^_`|~";

        /// `HTTP/1.1 200`: the version, a blank and the three digits of the status
        constexpr size_t kStatusLineMinBytes = 12;
        constexpr size_t kStatusDigitsAt = 9;
        constexpr size_t kStatusDigits = 3;
        constexpr int kFirstStatus = 100;
        constexpr int kLastStatus = 599;
        constexpr int kFirstFinalStatus = 200;
        constexpr int kFirstRedirectStatus = 300;
        constexpr int kFirstClientErrorStatus = 400;
        constexpr int kNoContentStatus = 204;
        constexpr int kNotModifiedStatus = 304;

        constexpr size_t kHexBase = 16;

        /// What the body of an answer reserves before it has grown: a length announced by a stranger is not trusted to the byte
        constexpr size_t kMaxFirstReserveBytes = 64 * 1024;

        namespace HeaderNames {
            constexpr StringView kContentLength = "content-length";
            constexpr StringView kTransferEncoding = "transfer-encoding";
            constexpr StringView kContentEncoding = "content-encoding";
            constexpr StringView kEtag = "etag";
            constexpr StringView kContentType = "content-type";
            constexpr StringView kIdentity = "identity";
            constexpr StringView kChunked = "chunked";
        }  // namespace HeaderNames

        /// What the writer puts in the request itself: a caller's header of such a name would be a second one, or the token outside its field
        constexpr Array<StringView, 7> kWrittenHeaders = {"host", "authorization", "content-length", "connection", "accept-encoding", "user-agent", "transfer-encoding"};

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

        bool IsValueText(StringView text) {
            return std::all_of(text.begin(), text.end(), IsValueCharacter);
        }

        /// The number of a `Content-Length`: digits and nothing else; one that does not fit is over every limit
        Optional<size_t> ParseLength(StringView text) {
            if (text.empty() || !std::all_of(text.begin(), text.end(), AsciiText::IsDigit)) {
                return std::nullopt;
            }
            return StringUtils::ParseNumber<size_t>(text).value_or(std::numeric_limits<size_t>::max());
        }

        size_t HexValue(char digit) {
            return AsciiText::IsDigit(digit) ? static_cast<size_t>(digit - '0') : static_cast<size_t>(AsciiText::ToLower(digit) - 'a') + 10;
        }

        void AppendLine(String& out, StringView name, StringView value) {
            out.append(name.data(), name.size());
            out.append(": ");
            out.append(value.data(), value.size());
            out.append(kLineEnd.data(), kLineEnd.size());
        }

        String Sentence(StringView text) {
            return String(text.data(), text.size());
        }

        bool IsInterim(int status) {
            return status < kFirstFinalStatus;
        }

        bool HasNoBody(int status) {
            return status == kNoContentStatus || status == kNotModifiedStatus;
        }

    }  // namespace

    std::expected<String, String> BuildHttpRequest(const HttpClientRequest& request) {
        const StringView method = request.method;
        if (method != kGet && method != kPost) {
            return std::unexpected(Sentence("the method is neither GET nor POST"));
        }
        if (!IsVisibleText(request.host)) {
            return std::unexpected(Sentence("the host is empty or has a blank or a control character"));
        }
        if (!StringView(request.path).starts_with('/') || !IsVisibleText(request.path)) {
            return std::unexpected(Sentence("the path does not start with '/' or has a blank or a control character"));
        }
        if (!request.bearerToken.empty() && !IsVisibleText(request.bearerToken)) {
            return std::unexpected(Sentence("the bearer token has a blank or a control character"));
        }
        if (method == kGet && !request.body.empty()) {
            return std::unexpected(Sentence("a GET has no body"));
        }
        for (const HttpHeader& header : request.headers) {
            if (!IsTokenText(header.name)) {
                return std::unexpected(Sentence("a header name is not a token"));
            }
            const String lowered = AsciiText::ToLowerString(header.name);
            if (std::find(kWrittenHeaders.begin(), kWrittenHeaders.end(), StringView(lowered)) != kWrittenHeaders.end()) {
                return std::unexpected(Format("the header '{}' is written by the client itself", QuoteForMessage(header.name)));
            }
            if (!IsValueText(header.value)) {
                return std::unexpected(Format("the value of the header '{}' has a control character", QuoteForMessage(header.name)));
            }
        }

        String bytes;
        bytes.append(method.data(), method.size());
        bytes.append(" ");
        bytes.append(request.path.data(), request.path.size());
        bytes.append(" HTTP/1.1");
        bytes.append(kLineEnd.data(), kLineEnd.size());
        AppendLine(bytes, "Host", request.host);
        AppendLine(bytes, "User-Agent", kUserAgent);
        AppendLine(bytes, "Accept-Encoding", "identity");
        AppendLine(bytes, "Connection", "close");
        if (!request.bearerToken.empty()) {
            String value = "Bearer ";
            value.append(request.bearerToken.data(), request.bearerToken.size());
            AppendLine(bytes, "Authorization", value);
        }
        for (const HttpHeader& header : request.headers) {
            AppendLine(bytes, header.name, header.value);
        }
        if (method == kPost) {
            AppendLine(bytes, "Content-Length", Format("{}", request.body.size()));
        }
        bytes.append(kLineEnd.data(), kLineEnd.size());
        bytes.append(request.body.data(), request.body.size());
        return bytes;
    }

    HttpResponseState HttpResponseReader::Feed(Span<const uint8_t> bytes) {
        while (_state == HttpResponseState::NeedMore && !bytes.empty()) {
            size_t taken = 0;
            switch (_phase) {
                case HttpResponsePhase::Head:
                    taken = FeedHead(bytes);
                    break;
                case HttpResponsePhase::FixedBody:
                    taken = FeedFixedBody(bytes);
                    break;
                case HttpResponsePhase::UntilClose:
                    taken = FeedUntilClose(bytes);
                    break;
                case HttpResponsePhase::ChunkSize:
                    taken = FeedChunkSize(bytes);
                    break;
                case HttpResponsePhase::ChunkData:
                    taken = FeedChunkData(bytes);
                    break;
                case HttpResponsePhase::ChunkDataEnd:
                    taken = FeedChunkDataEnd(bytes);
                    break;
                default:  // Trailers
                    taken = FeedTrailers(bytes);
                    break;
            }
            bytes = bytes.subspan(taken);
        }
        return _state;
    }

    HttpResponseState HttpResponseReader::Finish() {
        if (_state != HttpResponseState::NeedMore) {
            return _state;
        }
        if (_phase == HttpResponsePhase::UntilClose) {
            Complete();
        } else if (_phase == HttpResponsePhase::Head && _head.empty() && _interimResponses == 0) {
            Fail(HttpResponseFault::Protocol, Sentence("the server closed the connection without an answer"));
        } else {
            Fail(HttpResponseFault::Protocol, Sentence("the connection ended before the answer was whole"));
        }
        return _state;
    }

    size_t HttpResponseReader::FeedHead(Span<const uint8_t> bytes) {
        const size_t before = _head.size();
        const size_t taken = std::min(bytes.size(), kMaxHttpResponseHeadBytes - before);
        _head.append(reinterpret_cast<const char*>(bytes.data()), taken);

        // The empty line may lie across two feeds
        const size_t overlap = kHeadEnd.size() - 1;
        const size_t end = StringView(_head).find(kHeadEnd, before > overlap ? before - overlap : 0);
        if (end == StringView::npos) {
            if (_head.size() >= kMaxHttpResponseHeadBytes) {
                Fail(HttpResponseFault::Protocol, Sentence("the head of the answer is too long"));
            }
            return taken;
        }

        const size_t headSize = end + kHeadEnd.size();
        const size_t consumed = headSize - before;
        HeadFacts facts;
        if (!ParseHead(StringView(_head).substr(0, headSize), facts)) {
            return consumed;
        }
        _head.clear();
        if (IsInterim(facts.status)) {
            if (++_interimResponses > kMaxInterimResponses) {
                Fail(HttpResponseFault::Protocol, Sentence("too many interim answers"));
            }
            return consumed;
        }
        BeginBody(facts);
        return consumed;
    }

    bool HttpResponseReader::ParseHead(StringView head, HeadFacts& facts) {
        // Without the empty line, so every line that is left ends in CR LF; a CR or an LF alone stays in its line and is refused there
        StringView lines = head.substr(0, head.size() - kLineEnd.size());

        const size_t statusEnd = lines.find(kLineEnd);
        const StringView statusLine = lines.substr(0, statusEnd);
        lines.remove_prefix(statusEnd + kLineEnd.size());
        const bool statusLineFits = statusLine.size() >= kStatusLineMinBytes && statusLine.starts_with(kStatusLinePrefix) && (statusLine[7] == '0' || statusLine[7] == '1') && statusLine[8] == ' ' &&
                                    (statusLine.size() == kStatusLineMinBytes || statusLine[kStatusLineMinBytes] == ' ') && IsValueText(statusLine);
        const Optional<size_t> status = statusLineFits ? ParseLength(statusLine.substr(kStatusDigitsAt, kStatusDigits)) : std::nullopt;
        if (!status || *status < static_cast<size_t>(kFirstStatus) || *status > static_cast<size_t>(kLastStatus)) {
            Fail(HttpResponseFault::Protocol, Sentence("the answer does not start with an HTTP/1 status line"));
            return false;
        }
        facts.status = static_cast<int>(*status);

        size_t headerCount = 0;
        while (!lines.empty()) {
            const size_t end = lines.find(kLineEnd);
            const StringView line = lines.substr(0, end);
            lines.remove_prefix(end + kLineEnd.size());

            const size_t colon = line.find(':');
            // A blank before the colon or at the start (a folded line) is no token
            if (colon == StringView::npos || !IsTokenText(line.substr(0, colon))) {
                Fail(HttpResponseFault::Protocol, Sentence("a header line has no name or no colon"));
                return false;
            }
            const StringView value = AsciiText::TrimBlanks(line.substr(colon + 1));
            if (!IsValueText(value)) {
                Fail(HttpResponseFault::Protocol, Sentence("a header has a control character"));
                return false;
            }
            if (++headerCount > kMaxHttpResponseHeaders) {
                Fail(HttpResponseFault::Protocol, Sentence("the answer has too many headers"));
                return false;
            }

            const String name = AsciiText::ToLowerString(line.substr(0, colon));
            if (name == HeaderNames::kContentLength) {
                const Optional<size_t> length = ParseLength(value);
                if (!length) {
                    Fail(HttpResponseFault::Protocol, Sentence("the Content-Length is not a number"));
                    return false;
                }
                if (facts.contentLength && *facts.contentLength != *length) {
                    Fail(HttpResponseFault::Protocol, Sentence("the answer has two different Content-Lengths"));
                    return false;
                }
                facts.contentLength = *length;
            } else if (name == HeaderNames::kTransferEncoding) {
                if (facts.hasTransferEncoding) {
                    Fail(HttpResponseFault::Protocol, Sentence("the Transfer-Encoding is repeated"));
                    return false;
                }
                facts.hasTransferEncoding = true;
                facts.chunked = AsciiText::EqualsIgnoreCase(value, HeaderNames::kChunked);
            } else if (name == HeaderNames::kContentEncoding) {
                if (!value.empty() && !AsciiText::EqualsIgnoreCase(value, HeaderNames::kIdentity)) {
                    Fail(HttpResponseFault::Protocol, Sentence("the body is encoded, and this client does not decode"));
                    return false;
                }
            } else if (name == HeaderNames::kEtag) {
                if (facts.etag.empty()) {
                    facts.etag = Sentence(value);
                }
            } else if (name == HeaderNames::kContentType) {
                if (facts.contentType.empty()) {
                    facts.contentType = Sentence(value);
                }
            }
        }
        return true;
    }

    void HttpResponseReader::BeginBody(HeadFacts& facts) {
        if (facts.status >= kFirstRedirectStatus && facts.status < kFirstClientErrorStatus && facts.status != kNotModifiedStatus) {
            Fail(HttpResponseFault::Protocol, Format("the server answered {}: a redirect is not followed", facts.status));
            return;
        }
        _response.status = facts.status;
        _response.etag = std::move(facts.etag);
        _response.contentType = std::move(facts.contentType);
        if (HasNoBody(facts.status)) {
            Complete();
            return;
        }
        if (facts.hasTransferEncoding) {
            if (!facts.chunked) {
                Fail(HttpResponseFault::Protocol, Sentence("the Transfer-Encoding is not chunked"));
            } else if (facts.contentLength) {
                Fail(HttpResponseFault::Protocol, Sentence("the answer has a Content-Length and a Transfer-Encoding"));
            } else {
                _phase = HttpResponsePhase::ChunkSize;
            }
            return;
        }
        if (!facts.contentLength) {
            _phase = HttpResponsePhase::UntilClose;
            return;
        }
        if (*facts.contentLength > _maxBodyBytes) {
            Fail(HttpResponseFault::TooLarge, Format("the body is announced longer than {} bytes", _maxBodyBytes));
        } else if (*facts.contentLength == 0) {
            Complete();
        } else {
            _remaining = *facts.contentLength;
            _response.body.reserve(std::min(_remaining, kMaxFirstReserveBytes));
            _phase = HttpResponsePhase::FixedBody;
        }
    }

    size_t HttpResponseReader::FeedFixedBody(Span<const uint8_t> bytes) {
        const size_t taken = std::min(bytes.size(), _remaining);
        _response.body.append(reinterpret_cast<const char*>(bytes.data()), taken);
        _remaining -= taken;
        if (_remaining == 0) {
            Complete();
        }
        return taken;
    }

    size_t HttpResponseReader::FeedUntilClose(Span<const uint8_t> bytes) {
        if (bytes.size() > _maxBodyBytes - _response.body.size()) {
            Fail(HttpResponseFault::TooLarge, Format("the body is longer than {} bytes", _maxBodyBytes));
            return bytes.size();
        }
        _response.body.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return bytes.size();
    }

    size_t HttpResponseReader::TakeLine(Span<const uint8_t> bytes, bool& complete) {
        complete = false;
        for (size_t i = 0; i < bytes.size(); ++i) {
            const char letter = static_cast<char>(bytes[i]);
            if (letter == '\n') {
                if (_line.empty() || _line.back() != '\r') {
                    Fail(HttpResponseFault::Protocol, Sentence("a line of the chunked body ends without a CR"));
                } else {
                    _line.pop_back();
                    complete = true;
                }
                return i + 1;
            }
            if (_line.size() >= kMaxHttpChunkLineBytes) {
                Fail(HttpResponseFault::Protocol, Sentence("a line of the chunked body is too long"));
                return i + 1;
            }
            _line.push_back(letter);
        }
        return bytes.size();
    }

    size_t HttpResponseReader::FeedChunkSize(Span<const uint8_t> bytes) {
        bool complete = false;
        const size_t taken = TakeLine(bytes, complete);
        if (complete) {
            OnChunkSizeLine();
        }
        return taken;
    }

    void HttpResponseReader::OnChunkSizeLine() {
        const StringView line = _line;
        if (!IsValueText(line)) {
            Fail(HttpResponseFault::Protocol, Sentence("a chunk size line has a control character"));
            return;
        }
        size_t size = 0;
        size_t digits = 0;
        while (digits < line.size() && AsciiText::IsHexDigit(line[digits])) {
            const size_t digit = HexValue(line[digits]);
            if (size > (std::numeric_limits<size_t>::max() - digit) / kHexBase) {
                Fail(HttpResponseFault::TooLarge, Format("a chunk is longer than {} bytes", _maxBodyBytes));
                return;
            }
            size = size * kHexBase + digit;
            ++digits;
        }
        // What follows the digits is blanks and then the extensions, which are not read
        const StringView rest = line.substr(digits);
        const StringView afterBlanks = rest.substr(std::min(rest.find_first_not_of(AsciiText::kHeaderBlanks), rest.size()));
        if (digits == 0 || (!afterBlanks.empty() && afterBlanks.front() != ';')) {
            Fail(HttpResponseFault::Protocol, Sentence("a chunk size is not hex"));
            return;
        }
        if (size > _maxBodyBytes - _response.body.size()) {
            Fail(HttpResponseFault::TooLarge, Format("the body is longer than {} bytes", _maxBodyBytes));
            return;
        }
        _line.clear();
        if (size == 0) {
            _phase = HttpResponsePhase::Trailers;
        } else {
            _remaining = size;
            _phase = HttpResponsePhase::ChunkData;
        }
    }

    size_t HttpResponseReader::FeedChunkData(Span<const uint8_t> bytes) {
        const size_t taken = std::min(bytes.size(), _remaining);
        _response.body.append(reinterpret_cast<const char*>(bytes.data()), taken);
        _remaining -= taken;
        if (_remaining == 0) {
            _crlfRead = 0;
            _phase = HttpResponsePhase::ChunkDataEnd;
        }
        return taken;
    }

    size_t HttpResponseReader::FeedChunkDataEnd(Span<const uint8_t> bytes) {
        const char expected = _crlfRead == 0 ? '\r' : '\n';
        if (static_cast<char>(bytes[0]) != expected) {
            Fail(HttpResponseFault::Protocol, Sentence("a chunk does not end with CR LF"));
            return 1;
        }
        if (++_crlfRead == kLineEnd.size()) {
            _phase = HttpResponsePhase::ChunkSize;
        }
        return 1;
    }

    size_t HttpResponseReader::FeedTrailers(Span<const uint8_t> bytes) {
        bool complete = false;
        const size_t taken = TakeLine(bytes, complete);
        if (complete) {
            OnTrailerLine();
        }
        return taken;
    }

    void HttpResponseReader::OnTrailerLine() {
        if (_line.empty()) {
            Complete();
            return;
        }
        _trailerBytes += _line.size() + kLineEnd.size();
        if (!IsValueText(_line)) {
            Fail(HttpResponseFault::Protocol, Sentence("a trailer has a control character"));
        } else if (++_trailerLines > kMaxHttpTrailerLines || _trailerBytes > kMaxHttpTrailerBytes) {
            Fail(HttpResponseFault::Protocol, Sentence("the trailers are too long"));
        }
        _line.clear();
    }

    void HttpResponseReader::Fail(HttpResponseFault fault, String text) {
        _state = HttpResponseState::Failed;
        _fault = fault;
        _error = std::move(text);
        _response = HttpClientResponse{};
        _head = String();
        _line = String();
    }

    void HttpResponseReader::Complete() {
        _state = HttpResponseState::Done;
        _head = String();
        _line = String();
    }

}  // namespace BECore
