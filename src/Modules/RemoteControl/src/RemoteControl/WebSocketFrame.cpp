#include "WebSocketFrame.h"

namespace BECore {

    namespace {

        constexpr uint8_t kFinBit = 0x80;
        constexpr uint8_t kReservedBits = 0x70;
        constexpr uint8_t kOpcodeMask = 0x0F;
        constexpr uint8_t kMaskBit = 0x80;
        constexpr uint8_t kLengthMask = 0x7F;
        constexpr uint8_t kLength16Marker = 126;  // the length is in the next 2 bytes
        constexpr uint8_t kLength64Marker = 127;  // the length is in the next 8 bytes
        constexpr size_t kMaskSize = 4;
        constexpr size_t kCloseCodeSize = 2;
        constexpr size_t kMaxHeaderSize = 1 + 1 + 8 + kMaskSize;  // flags, length marker, 64-bit length, masking key
        constexpr uint8_t kFirstControlOpcode = 0x8;
        constexpr size_t kReadChunkSize = 16 * 1024;  // one receive of ReadWebSocketMessages()

        bool IsControlOpcode(uint8_t opcode) {
            return opcode >= kFirstControlOpcode;
        }

        bool IsKnownOpcode(uint8_t opcode) {
            return opcode == WebSocketOpcode::kContinuation || opcode == WebSocketOpcode::kText || opcode == WebSocketOpcode::kBinary || opcode == WebSocketOpcode::kClose ||
                   opcode == WebSocketOpcode::kPing || opcode == WebSocketOpcode::kPong;
        }

        /// The close codes that may appear on the wire (RFC 6455 section 7.4): 1004, 1005, 1006 and 1015 are reserved
        bool IsSendableCloseCode(uint16_t code) {
            return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) || (code >= 3000 && code <= 4999);
        }

        /// How many bytes after the first two hold the length of a payload of @p payloadBytes
        size_t ExtendedLengthSize(size_t payloadBytes) {
            if (payloadBytes < kLength16Marker) {
                return 0;
            }
            return payloadBytes <= std::numeric_limits<uint16_t>::max() ? 2 : 8;
        }

        /// Writes the low @p byteCount bytes of @p value, most significant first; returns @p byteCount
        size_t WriteBigEndian(uint8_t* target, uint64_t value, size_t byteCount) {
            for (size_t i = 0; i < byteCount; ++i) {
                target[i] = static_cast<uint8_t>(value >> (8 * (byteCount - 1 - i)));
            }
            return byteCount;
        }

        uint64_t ReadBigEndian(const uint8_t* bytes, size_t byteCount) {
            uint64_t value = 0;
            for (size_t i = 0; i < byteCount; ++i) {
                value = (value << 8) | bytes[i];
            }
            return value;
        }

        std::unexpected<WebSocketProtocolError> Violation(uint16_t closeCode, String reason) {
            return std::unexpected(WebSocketProtocolError{closeCode, std::move(reason)});
        }

    }  // namespace

    size_t GetWebSocketFrameSize(size_t payloadBytes, bool masked) {
        return 2 + ExtendedLengthSize(payloadBytes) + (masked ? kMaskSize : 0) + payloadBytes;
    }

    void AppendFrame(Vector<uint8_t>& out, uint8_t opcode, Span<const uint8_t> payload, Optional<WebSocketMask> mask, bool fin) {
        Array<uint8_t, kMaxHeaderSize> header{};
        size_t headerSize = 0;
        header[headerSize++] = static_cast<uint8_t>((fin ? kFinBit : 0) | (opcode & kOpcodeMask));

        const uint8_t maskBit = mask ? kMaskBit : 0;
        const size_t lengthSize = ExtendedLengthSize(payload.size());
        if (lengthSize == 0) {
            header[headerSize++] = static_cast<uint8_t>(maskBit | payload.size());
        } else {
            header[headerSize++] = static_cast<uint8_t>(maskBit | (lengthSize == 2 ? kLength16Marker : kLength64Marker));
            headerSize += WriteBigEndian(header.data() + headerSize, payload.size(), lengthSize);
        }
        if (mask) {
            for (size_t i = 0; i < kMaskSize; ++i) {
                header[headerSize++] = (*mask)[i];
            }
        }

        out.reserve(out.size() + GetWebSocketFrameSize(payload.size(), mask.has_value()));
        // Plain pointers: an Array iterator is a pointer in EASTL, and its insert does not take MSVC's class iterator of a std:: container
        out.insert(out.end(), header.data(), header.data() + headerSize);
        if (!mask) {
            out.insert(out.end(), payload.data(), payload.data() + payload.size());
            return;
        }
        const size_t payloadStart = out.size();
        out.resize(payloadStart + payload.size());
        uint8_t* target = out.data() + payloadStart;
        for (size_t i = 0; i < payload.size(); ++i) {
            target[i] = static_cast<uint8_t>(payload[i] ^ (*mask)[i % kMaskSize]);
        }
    }

    Vector<uint8_t> EncodeFrame(uint8_t opcode, Span<const uint8_t> payload, Optional<WebSocketMask> mask, bool fin) {
        Vector<uint8_t> frame;
        AppendFrame(frame, opcode, payload, mask, fin);
        return frame;
    }

    Vector<uint8_t> EncodeTextFrame(StringView text, Optional<WebSocketMask> mask) {
        return EncodeFrame(WebSocketOpcode::kText, Span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()), mask);
    }

    Vector<uint8_t> EncodeClosePayload(uint16_t code, StringView reason) {
        Vector<uint8_t> payload(kCloseCodeSize);
        WriteBigEndian(payload.data(), code, kCloseCodeSize);
        const size_t reasonSize = std::min(reason.size(), kMaxControlPayload - kCloseCodeSize);
        payload.insert(payload.end(), reinterpret_cast<const uint8_t*>(reason.data()), reinterpret_cast<const uint8_t*>(reason.data()) + reasonSize);
        return payload;
    }

    Vector<uint8_t> EncodeCloseFrame(uint16_t code, StringView reason, Optional<WebSocketMask> mask) {
        const Vector<uint8_t> payload = EncodeClosePayload(code, reason);
        return EncodeFrame(WebSocketOpcode::kClose, Span<const uint8_t>(payload.data(), payload.size()), mask);
    }

    void WebSocketFrameParser::Feed(Span<const uint8_t> bytes) {
        if (_error) {
            return;  // the connection is being closed: what still arrives is not kept
        }
        if (_readPosition > 0) {
            _buffer.erase(_buffer.begin(), _buffer.begin() + static_cast<ptrdiff_t>(_readPosition));
            _readPosition = 0;
        }
        _buffer.insert(_buffer.end(), bytes.begin(), bytes.end());
    }

    std::expected<Optional<WebSocketMessageView>, WebSocketProtocolError> WebSocketFrameParser::Fail(uint16_t closeCode, String reason) {
        _error = WebSocketProtocolError{closeCode, std::move(reason)};
        _buffer.clear();
        _buffer.set_capacity(0);
        _readPosition = 0;
        _fragments.clear();
        _fragments.set_capacity(0);
        _fragmentsDelivered = false;
        _inFragmentedMessage = false;
        return std::unexpected(*_error);
    }

    std::expected<Optional<WebSocketMessage>, WebSocketProtocolError> WebSocketFrameParser::Pop() {
        const auto view = PopView();
        if (!view) {
            return std::unexpected(view.error());
        }
        if (!view->has_value()) {
            return Optional<WebSocketMessage>();
        }
        WebSocketMessage message;
        message.kind = (*view)->kind;
        message.closeCode = (*view)->closeCode;
        message.payload.assign((*view)->payload.data(), (*view)->payload.data() + (*view)->payload.size());
        return Optional<WebSocketMessage>(std::move(message));
    }

    std::expected<Optional<WebSocketMessageView>, WebSocketProtocolError> WebSocketFrameParser::PopView() {
        if (_error) {
            return std::unexpected(*_error);
        }
        if (_fragmentsDelivered) {
            _fragments.clear();  // the capacity stays for the next fragmented message
            _fragmentsDelivered = false;
        }

        // A frame that is not the last fragment of a message produces no message: go on with the next buffered frame
        for (;;) {
            const auto header = ReadHeader();
            if (!header) {
                return Fail(header.error().closeCode, header.error().reason);
            }
            if (!header->has_value()) {
                return Optional<WebSocketMessageView>();
            }

            const FrameHeader& frame = **header;
            const size_t payloadSize = static_cast<size_t>(frame.payloadLength);
            const size_t frameSize = frame.headerSize + payloadSize;
            if (_buffer.size() - _readPosition < frameSize) {
                return Optional<WebSocketMessageView>();
            }

            // A frame is read once: _readPosition moves past it, so the in-place unmasking is never applied twice
            uint8_t* payload = _buffer.data() + _readPosition + frame.headerSize;
            if (_sender == WebSocketPeer::Client) {
                for (size_t i = 0; i < payloadSize; ++i) {
                    payload[i] ^= frame.mask[i % kMaskSize];
                }
            }
            _readPosition += frameSize;

            auto accepted = Accept(frame, Span<const uint8_t>(payload, payloadSize));
            if (!accepted || accepted->has_value()) {
                return accepted;
            }
        }
    }

    std::expected<Optional<WebSocketFrameParser::FrameHeader>, WebSocketProtocolError> WebSocketFrameParser::ReadHeader() const {
        const uint8_t* data = _buffer.data() + _readPosition;
        const size_t available = _buffer.size() - _readPosition;
        if (available < 2) {
            return Optional<FrameHeader>();
        }

        FrameHeader header;
        header.fin = (data[0] & kFinBit) != 0;
        header.opcode = data[0] & kOpcodeMask;
        if ((data[0] & kReservedBits) != 0) {
            return Violation(WebSocketCloseCode::kProtocolError, "reserved bits are set");
        }
        if (!IsKnownOpcode(header.opcode)) {
            return Violation(WebSocketCloseCode::kProtocolError, Format("unknown opcode {}", static_cast<unsigned>(header.opcode)));
        }
        const bool isMasked = (data[1] & kMaskBit) != 0;
        if (_sender == WebSocketPeer::Client && !isMasked) {
            return Violation(WebSocketCloseCode::kProtocolError, "the frames of a client have to be masked");
        }
        if (_sender == WebSocketPeer::Server && isMasked) {
            return Violation(WebSocketCloseCode::kProtocolError, "the frames of a server must not be masked");
        }

        const uint8_t lengthCode = data[1] & kLengthMask;
        const bool isControl = IsControlOpcode(header.opcode);
        if (isControl && !header.fin) {
            return Violation(WebSocketCloseCode::kProtocolError, "a control frame cannot be fragmented");
        }
        if (isControl && lengthCode > kMaxControlPayload) {
            return Violation(WebSocketCloseCode::kProtocolError, "a control frame is longer than 125 bytes");
        }

        size_t position = 2;
        header.payloadLength = lengthCode;
        if (lengthCode == kLength16Marker || lengthCode == kLength64Marker) {
            const size_t lengthBytes = (lengthCode == kLength16Marker) ? 2 : 8;
            if (available < position + lengthBytes) {
                return Optional<FrameHeader>();
            }
            header.payloadLength = ReadBigEndian(data + position, lengthBytes);
            position += lengthBytes;
        }

        // The limit is checked on the announced length, before any of the payload is stored
        if (!isControl && (header.payloadLength > _maxMessageBytes || _fragments.size() + header.payloadLength > _maxMessageBytes)) {
            return Violation(WebSocketCloseCode::kMessageTooBig, Format("a message is longer than {} bytes", _maxMessageBytes));
        }

        if (isMasked) {
            if (available < position + kMaskSize) {
                return Optional<FrameHeader>();
            }
            std::memcpy(header.mask.data(), data + position, kMaskSize);
            position += kMaskSize;
        }  // an unmasked frame keeps the all-zero key, which leaves the payload as it is
        header.headerSize = position;
        return Optional<FrameHeader>(header);
    }

    std::expected<Optional<WebSocketMessageView>, WebSocketProtocolError> WebSocketFrameParser::Accept(const FrameHeader& header, Span<const uint8_t> payload) {
        WebSocketMessageView message;
        switch (header.opcode) {
            case WebSocketOpcode::kContinuation:
                if (!_inFragmentedMessage) {
                    return Fail(WebSocketCloseCode::kProtocolError, "a continuation frame has no message to continue");
                }
                _fragments.insert(_fragments.end(), payload.data(), payload.data() + payload.size());
                if (!header.fin) {
                    return Optional<WebSocketMessageView>();
                }
                message.kind = _fragmentKind;
                message.payload = Span<const uint8_t>(_fragments.data(), _fragments.size());
                _fragmentsDelivered = true;
                _inFragmentedMessage = false;
                return Optional<WebSocketMessageView>(message);

            case WebSocketOpcode::kText:
            case WebSocketOpcode::kBinary:
                if (_inFragmentedMessage) {
                    return Fail(WebSocketCloseCode::kProtocolError, "a new message starts before the previous one has ended");
                }
                message.kind = (header.opcode == WebSocketOpcode::kText) ? WebSocketMessageKind::Text : WebSocketMessageKind::Binary;
                if (!header.fin) {
                    _inFragmentedMessage = true;
                    _fragmentKind = message.kind;
                    _fragments.assign(payload.data(), payload.data() + payload.size());
                    return Optional<WebSocketMessageView>();
                }
                message.payload = payload;
                return Optional<WebSocketMessageView>(message);

            case WebSocketOpcode::kPing:
            case WebSocketOpcode::kPong:
                message.kind = (header.opcode == WebSocketOpcode::kPing) ? WebSocketMessageKind::Ping : WebSocketMessageKind::Pong;
                message.payload = payload;
                return Optional<WebSocketMessageView>(message);

            default:  // WebSocketOpcode::kClose: ReadHeader() has let no other opcode through
                message.kind = WebSocketMessageKind::Close;
                if (payload.size() == 1) {
                    return Fail(WebSocketCloseCode::kProtocolError, "a close frame cannot have a payload of one byte");
                }
                if (payload.size() >= kCloseCodeSize) {
                    const auto code = static_cast<uint16_t>(ReadBigEndian(payload.data(), kCloseCodeSize));
                    if (!IsSendableCloseCode(code)) {
                        return Fail(WebSocketCloseCode::kProtocolError, Format("the close code {} is not valid", code));
                    }
                    message.closeCode = code;
                    message.payload = payload.subspan(kCloseCodeSize);
                }
                return Optional<WebSocketMessageView>(message);
        }
    }

    void ReadWebSocketMessages(WebSocketFrameParser& parser, Span<const uint8_t> pending, FunctionRef<Optional<size_t>(Span<uint8_t>)> receive, FunctionRef<bool(WebSocketMessageView)> onMessage,
                               FunctionRef<void(const WebSocketProtocolError&)> onProtocolError) {
        // The zone ends before a callback runs, so the parse is not counted with the dispatch; the blocking receive is outside it
        const auto feed = [&parser](Span<const uint8_t> bytes) {
            BE_PROFILE_SCOPE("WS read");
            parser.Feed(bytes);
        };
        const auto pop = [&parser] {
            BE_PROFILE_SCOPE("WS read");
            return parser.PopView();
        };
        feed(pending);

        Array<uint8_t, kReadChunkSize> chunk;
        for (;;) {
            for (;;) {
                const auto popped = pop();
                if (!popped) {
                    onProtocolError(popped.error());
                    return;
                }
                if (!popped->has_value()) {
                    break;
                }
                if (!onMessage(**popped)) {
                    return;
                }
            }

            const Optional<size_t> received = receive(Span<uint8_t>(chunk.data(), chunk.size()));
            if (!received) {
                return;
            }
            feed(Span<const uint8_t>(chunk.data(), *received));
        }
    }

}  // namespace BECore
