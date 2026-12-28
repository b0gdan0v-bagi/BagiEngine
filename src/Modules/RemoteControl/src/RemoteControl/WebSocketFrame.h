#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>

namespace BECore {

    /// Opcodes of RFC 6455, section 5.2
    namespace WebSocketOpcode {
        inline constexpr uint8_t kContinuation = 0x0;
        inline constexpr uint8_t kText = 0x1;
        inline constexpr uint8_t kBinary = 0x2;
        inline constexpr uint8_t kClose = 0x8;
        inline constexpr uint8_t kPing = 0x9;
        inline constexpr uint8_t kPong = 0xA;
    }  // namespace WebSocketOpcode

    /// Close codes of RFC 6455, section 7.4.1
    namespace WebSocketCloseCode {
        inline constexpr uint16_t kNormal = 1000;
        inline constexpr uint16_t kGoingAway = 1001;
        inline constexpr uint16_t kProtocolError = 1002;
        inline constexpr uint16_t kUnsupportedData = 1003;
        inline constexpr uint16_t kNoStatusReceived = 1005;  // never sent: the value of a close frame that has no code
        inline constexpr uint16_t kAbnormalClosure = 1006;   // never sent: the connection ended without a close frame
        inline constexpr uint16_t kPolicyViolation = 1008;
        inline constexpr uint16_t kMessageTooBig = 1009;
        inline constexpr uint16_t kTryAgainLater = 1013;  // the server is full or busy: connect again later
    }  // namespace WebSocketCloseCode

    /// Longest payload of a control frame (close, ping, pong), RFC 6455 section 5.5
    inline constexpr size_t kMaxControlPayload = 125;

    /// The message limit of a transport that is given none; the control API and the rooms pass their own
    inline constexpr size_t kWebSocketDefaultMaxMessageBytes = 1024 * 1024;

    /// Masking key of a client frame
    using WebSocketMask = Array<uint8_t, 4>;

    /// The bytes of a whole frame that holds @p payloadBytes, its header included (with the masking key when @p masked)
    [[nodiscard]] size_t GetWebSocketFrameSize(size_t payloadBytes, bool masked = false);

    /**
     * @brief Appends one frame to @p out: one `reserve` for the header and the payload, then one copy of the payload (masked or not).
     *
     * `reserve` asks for exactly what this frame needs, so a caller that appends many frames to one vector reserves their sum first.
     * A server sends its frames unmasked. @p mask is for clients and tests: a frame with a key is masked, as a client's frames have to
     * be. @p fin false starts or continues a fragmented message.
     */
    void AppendFrame(Vector<uint8_t>& out, uint8_t opcode, Span<const uint8_t> payload, Optional<WebSocketMask> mask = std::nullopt, bool fin = true);

    /// Encodes one frame into a new vector (`AppendFrame` on an empty one)
    [[nodiscard]] Vector<uint8_t> EncodeFrame(uint8_t opcode, Span<const uint8_t> payload, Optional<WebSocketMask> mask = std::nullopt, bool fin = true);

    /// A text frame holding @p text
    [[nodiscard]] Vector<uint8_t> EncodeTextFrame(StringView text, Optional<WebSocketMask> mask = std::nullopt);

    /// The payload of a close frame: the code, then @p reason cut between UTF-8 characters to fit a control frame
    [[nodiscard]] Vector<uint8_t> EncodeClosePayload(uint16_t code, StringView reason = {});

    /// A close frame with @p code and @p reason, cut as EncodeClosePayload() cuts it
    [[nodiscard]] Vector<uint8_t> EncodeCloseFrame(uint16_t code, StringView reason = {}, Optional<WebSocketMask> mask = std::nullopt);

    CORE_ENUM(WebSocketMessageKind, uint8_t, Text, Binary, Ping, Pong, Close)

    /// A complete message of the peer: a text or binary message put together from its fragments, or a control frame
    struct WebSocketMessage {
        WebSocketMessageKind kind = WebSocketMessageKind::Text;
        Vector<uint8_t> payload;                                     // Close: the reason, without the code
        uint16_t closeCode = WebSocketCloseCode::kNoStatusReceived;  // Close only

        /// The payload as text (Text, Ping, Pong and the reason of a Close)
        [[nodiscard]] StringView GetText() const {
            return StringView(reinterpret_cast<const char*>(payload.data()), payload.size());
        }
    };

    /// A message of the peer that is still inside the parser: an unfragmented one in the parser's input buffer, a fragmented one in its fragment
    /// buffer. Valid until the next `Feed()`, `Pop()` or `PopView()` of the parser that returned it; a holder that needs it longer copies it
    /// (`WebSocketFrameParser::Pop()` does).
    struct WebSocketMessageView {
        WebSocketMessageKind kind = WebSocketMessageKind::Text;
        Span<const uint8_t> payload;                                 // Close: the reason, without the code
        uint16_t closeCode = WebSocketCloseCode::kNoStatusReceived;  // Close only

        /// The payload as text (Text, Ping, Pong and the reason of a Close)
        [[nodiscard]] StringView GetText() const {
            return StringView(reinterpret_cast<const char*>(payload.data()), payload.size());
        }
    };

    /// Who sends the frames a parser reads: the frames of a client are masked, those of a server are not (RFC 6455, section 5.1)
    CORE_ENUM(WebSocketPeer, uint8_t, Client, Server)

    /// The peer broke the protocol (a client for a server's parser, a server for a client's): the connection has to be closed with @p closeCode
    struct WebSocketProtocolError {
        uint16_t closeCode = WebSocketCloseCode::kProtocolError;
        String reason;
    };

    /**
     * @brief Turns the bytes that a client sends into messages (RFC 6455, section 5).
     *
     * Feed() takes bytes in pieces of any size; PopView() and Pop() return the messages that are complete. A client's frames have to be
     * masked, RSV bits zero, control frames at most 125 bytes and not fragmented; a message may not exceed the limit: the
     * length in the frame header is checked before the payload is stored, so a client cannot make the server buffer more.
     *
     * The parser reads the frames of a client by default; WebSocketPeer::Server makes it the parser of a client that
     * reads a server: the frames must then be unmasked (a masked one is a protocol error). Everything else is shared.
     *
     * The first violation is final: every later Pop() returns the same error and the caller closes the connection. The parser
     * drops what it held at that moment and takes no more bytes (Feed() does nothing), so a peer that goes on sending while the
     * connection closes costs no memory.
     * The parser does not check that text is UTF-8 (RFC 6455 section 5.6 asks for it), in either role. The control API answers text
     * that is not valid JSON with a parse_error, which is enough for a development tool; the room server checks UTF-8 only in a
     * player name (SanitizePlayerName), and the game client reads the text of a server as it comes.
     *
     * PopView() copies nothing: it unmasks the payload where it lies in the input buffer, and a fragmented message is put together in
     * a buffer that keeps its capacity. The view dies at the next Feed(), Pop() or PopView(). Pop() is PopView() plus one copy into an
     * owning WebSocketMessage, for callers that keep the message.
     */
    class WebSocketFrameParser {
    public:
        /// @p sender is who sent the bytes that are fed
        explicit WebSocketFrameParser(size_t maxMessageBytes = kWebSocketDefaultMaxMessageBytes, WebSocketPeer sender = WebSocketPeer::Client) : _maxMessageBytes(maxMessageBytes), _sender(sender) {}

        void Feed(Span<const uint8_t> bytes);

        /// The next complete message, nullopt when more bytes are needed; the errors are those of Pop(). Valid until the next Feed(), Pop() or PopView()
        [[nodiscard]] std::expected<Optional<WebSocketMessageView>, WebSocketProtocolError> PopView();

        /// PopView() with the payload copied: the message stays valid when the parser goes on
        [[nodiscard]] std::expected<Optional<WebSocketMessage>, WebSocketProtocolError> Pop();

        /// The bytes the parser holds for a frame or a message that is not complete: the unread part of what was fed plus the fragments so far. At most
        /// the limit and one frame header once Pop() has returned nullopt
        [[nodiscard]] size_t BufferedBytes() const {
            return (_buffer.size() - _readPosition) + (_fragmentsDelivered ? 0 : _fragments.size());
        }

    private:
        struct FrameHeader {
            bool fin = false;
            uint8_t opcode = 0;
            uint64_t payloadLength = 0;
            size_t headerSize = 0;  // the bytes before the payload, the masking key included
            WebSocketMask mask{};
        };

        /// Reads the header at the read position: nullopt when it is not complete yet, an error when it is not valid
        [[nodiscard]] std::expected<Optional<FrameHeader>, WebSocketProtocolError> ReadHeader() const;
        /// @p payload is the unmasked payload of the frame, inside _buffer
        [[nodiscard]] std::expected<Optional<WebSocketMessageView>, WebSocketProtocolError> Accept(const FrameHeader& header, Span<const uint8_t> payload);
        [[nodiscard]] std::expected<Optional<WebSocketMessageView>, WebSocketProtocolError> Fail(uint16_t closeCode, String reason);

        size_t _maxMessageBytes;
        WebSocketPeer _sender;
        Vector<uint8_t> _buffer;
        size_t _readPosition = 0;  // what is before it has been consumed; Feed() drops it
        Optional<WebSocketProtocolError> _error;

        bool _inFragmentedMessage = false;
        WebSocketMessageKind _fragmentKind = WebSocketMessageKind::Text;
        Vector<uint8_t> _fragments;
        bool _fragmentsDelivered = false;  // _fragments holds the message PopView() returned last; the next call empties it
    };

    /**
     * @brief The read loop of a connection: feeds @p parser with @p pending (what came behind the handshake) and then with what
     * @p receive reads, and hands every message to @p onMessage.
     *
     * @p receive fills the buffer it gets and returns the byte count, or no value to end the loop. The loop also ends when
     * @p onMessage returns false, and on a protocol violation after @p onProtocolError ran. The view a message holds is valid
     * during the call only.
     */
    void ReadWebSocketMessages(WebSocketFrameParser& parser, Span<const uint8_t> pending, FunctionRef<Optional<size_t>(Span<uint8_t>)> receive, FunctionRef<bool(WebSocketMessageView)> onMessage,
                               FunctionRef<void(const WebSocketProtocolError&)> onProtocolError);

}  // namespace BECore
