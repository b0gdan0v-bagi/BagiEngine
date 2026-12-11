#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonWriter.h>
#include <Common/JsonDoc.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Rooms/RoomErrors.h>
#include <Rooms/RoomProtocol.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kPlainPing = R"({"v":1,"type":"ping"})";

        String ErrorCodeOf(const std::expected<ClientMessage, ControlError>& parsed) {
            return parsed ? String("<ok>") : parsed.error().code;
        }

        String ErrorCodeOfText(StringView text, size_t maxBytes = RoomLimits::kMaxMessageBytes) {
            return ErrorCodeOf(ParseClientMessage(text, maxBytes));
        }

        String Repeat(char c, size_t count) {
            return String(count, c);
        }

        /// A message of @p type with the members of @p members (a JSON object text without braces, may be empty)
        String Message(StringView type, StringView members = {}) {
            String text = Format(R"({{"v":1,"type":"{}")", type);
            if (!members.empty()) {
                text.append(",");
                text.append(members.data(), members.size());
            }
            text.append("}");
            return text;
        }

        template <typename T>
        const T* As(const std::expected<ClientMessage, ControlError>& parsed) {
            if (!parsed) {
                return nullptr;
            }
            return std::get_if<T>(&*parsed);
        }

        struct BadInput {
            const char* label;
            String text;
            const char* code;
        };

    }  // namespace

    static_assert(kRoomProtocolVersion == 1);
    static_assert(std::variant_size_v<ClientMessage> == 10);

    TEST(RoomProtocolTest, CompileTimeChecks) {
        static_assert(std::is_same_v<std::variant_alternative_t<0, ClientMessage>, CreateRoomMessage>);
        SUCCEED();
    }

    // ---- Client messages: parse ---------------------------------------------------------------------------------------------------

    TEST(RoomProtocolTest, CreateRoomParses) {
        const auto parsed = ParseClientMessage(R"({"v":1,"type":"create_room","game":"mahjong","name":"  Ann  ","options":{"rounds":2}})");
        const auto* message = As<CreateRoomMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->game, "mahjong");
        EXPECT_EQ(message->name, "Ann");
        EXPECT_EQ(message->options, R"({"rounds":2})");
    }

    TEST(RoomProtocolTest, CreateRoomKeepsTheOptionsCompactWhateverBlanksTheClientSent) {
        const auto parsed = ParseClientMessage(Message("create_room", "\"game\":\"g\",\"name\":\"Bob\",\"options\":{ \"b\" : [ 1 , {\"x\":\"a\\u0041\\n\"} ] ,\n \"a\" : null }"));
        const auto* message = As<CreateRoomMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->options, R"({"b":[1,{"x":"aA\n"}],"a":null})");
    }

    TEST(RoomProtocolTest, CreateRoomWithoutOptionsHasAnEmptyObject) {
        const auto parsed = ParseClientMessage(Message("create_room", R"("game":"g","name":"Bob")"));
        const auto* message = As<CreateRoomMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->options, "{}");
    }

    TEST(RoomProtocolTest, CreateRoomOptionsMustBeAnObject) {
        for (const char* options : {"null", "[]", "[1]", "\"x\"", "5", "true", "1.5"}) {
            const String text = Message("create_room", Format(R"("game":"g","name":"Bob","options":{})", options));
            EXPECT_EQ(ErrorCodeOfText(text), RoomErrors::kBadMessage) << options;
        }
    }

    TEST(RoomProtocolTest, JoinByCodeNormalisesTheCode) {
        const auto parsed = ParseClientMessage(R"({"v":1,"type":"join_room","code":"k7m2x","name":"Bob"})");
        const auto* message = As<JoinRoomMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->code, "K7M2X");
        EXPECT_EQ(message->name, "Bob");
        EXPECT_FALSE(message->IsReconnect());
    }

    TEST(RoomProtocolTest, JoinByTokenIsAReconnect) {
        const auto parsed = ParseClientMessage(R"({"v":1,"type":"join_room","code":"K7M2X","token":"0123456789abcdef0123456789abcdef"})");
        const auto* message = As<JoinRoomMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_TRUE(message->IsReconnect());
        EXPECT_EQ(message->token, "0123456789abcdef0123456789abcdef");
        EXPECT_TRUE(message->name.empty());
    }

    TEST(RoomProtocolTest, ChooseSeatKeepsAnyInteger) {
        for (const int64_t seat : {int64_t{0}, int64_t{3}, int64_t{-1}, int64_t{999999999999}}) {
            const auto parsed = ParseClientMessage(Message("choose_seat", Format(R"("seat":{})", seat)));
            const auto* message = As<ChooseSeatMessage>(parsed);
            ASSERT_NE(message, nullptr) << seat;
            EXPECT_EQ(message->seat, seat);
        }
    }

    TEST(RoomProtocolTest, ActionKeepsTheVersionAndTheObject) {
        const auto parsed = ParseClientMessage(R"({"v":1,"type":"action","version":7,"action":{"type":"play","card":"c1_2"}})");
        const auto* message = As<ActionMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->version, 7u);
        EXPECT_EQ(message->action, R"({"type":"play","card":"c1_2"})");
    }

    TEST(RoomProtocolTest, MessagesWithoutFieldsParse) {
        EXPECT_NE(As<StartMessage>(ParseClientMessage(Message("start"))), nullptr);
        EXPECT_NE(As<LeaveMessage>(ParseClientMessage(Message("leave"))), nullptr);
        EXPECT_NE(As<PingMessage>(ParseClientMessage(kPlainPing)), nullptr);
    }

    TEST(RoomProtocolTest, UnknownMembersAreIgnored) {
        EXPECT_NE(As<PingMessage>(ParseClientMessage(R"({"v":1,"type":"ping","extra":[1,2,{"a":null}],"seat":"x"})")), nullptr);
    }

    TEST(RoomProtocolTest, CreateRoomPublicIsABooleanAndAbsentMeansPrivate) {
        const auto absent = ParseClientMessage(Message("create_room", R"("game":"g","name":"Bob")"));
        ASSERT_NE(As<CreateRoomMessage>(absent), nullptr);
        EXPECT_FALSE(As<CreateRoomMessage>(absent)->isPublic);

        const auto isPublic = ParseClientMessage(Message("create_room", R"("game":"g","name":"Bob","public":true)"));
        ASSERT_NE(As<CreateRoomMessage>(isPublic), nullptr);
        EXPECT_TRUE(As<CreateRoomMessage>(isPublic)->isPublic);

        const auto isPrivate = ParseClientMessage(Message("create_room", R"("game":"g","name":"Bob","public":false)"));
        ASSERT_NE(As<CreateRoomMessage>(isPrivate), nullptr);
        EXPECT_FALSE(As<CreateRoomMessage>(isPrivate)->isPublic);
    }

    TEST(RoomProtocolTest, CreateRoomPublicOfAnotherTypeIsBadMessage) {
        for (const char* value : {"\"true\"", "\"\"", "1", "0", "null", "[]", "[true]", "{}", "1.5"}) {
            const String text = Message("create_room", Format(R"("game":"g","name":"Bob","public":{})", value));
            EXPECT_EQ(ErrorCodeOfText(text), RoomErrors::kBadMessage) << value;
        }
    }

    TEST(RoomProtocolTest, CreateRoomIsWrittenWithPublicOnlyWhenTrue) {
        CreateRoomMessage create;
        create.game = "g";
        create.name = "Bob";
        EXPECT_FALSE(FindParam(JsonDoc(SerializeClientMessage(create)).Root(), "public").has_value());
        create.isPublic = true;
        const JsonDoc written(SerializeClientMessage(create));
        EXPECT_EQ(GetParamBool(written.Root(), "public"), true);
        const auto parsed = ParseClientMessage(SerializeClientMessage(create));
        ASSERT_NE(As<CreateRoomMessage>(parsed), nullptr);
        EXPECT_TRUE(As<CreateRoomMessage>(parsed)->isPublic);
    }

    TEST(RoomProtocolTest, CreateRoomTurnLimitTellsNothingAskedFromNoLimitAsked) {
        const auto absent = ParseClientMessage(Message("create_room", R"("game":"g","name":"Bob")"));
        ASSERT_NE(As<CreateRoomMessage>(absent), nullptr);
        EXPECT_FALSE(As<CreateRoomMessage>(absent)->turnLimit.has_value());

        const std::chrono::milliseconds longest = RoomLimits::kMaxTurnLimit;
        for (const std::chrono::milliseconds limit : {std::chrono::milliseconds(0), std::chrono::milliseconds(30000), longest}) {
            const auto parsed = ParseClientMessage(Message("create_room", Format(R"("game":"g","name":"Bob","turnLimitMs":{})", limit.count())));
            ASSERT_NE(As<CreateRoomMessage>(parsed), nullptr) << limit.count();
            EXPECT_EQ(As<CreateRoomMessage>(parsed)->turnLimit, Optional<std::chrono::milliseconds>(limit));
        }
    }

    TEST(RoomProtocolTest, CreateRoomIsWrittenWithATurnLimitWheneverOneIsSet) {
        CreateRoomMessage create;
        create.game = "g";
        create.name = "Bob";
        EXPECT_FALSE(FindParam(JsonDoc(SerializeClientMessage(create)).Root(), "turnLimitMs").has_value());
        const std::chrono::milliseconds longest = RoomLimits::kMaxTurnLimit;
        for (const std::chrono::milliseconds limit : {std::chrono::milliseconds(0), std::chrono::milliseconds(30000), longest}) {
            create.turnLimit = limit;
            const auto parsed = ParseClientMessage(SerializeClientMessage(create));
            ASSERT_NE(As<CreateRoomMessage>(parsed), nullptr) << limit.count();
            EXPECT_EQ(As<CreateRoomMessage>(parsed)->turnLimit, create.turnLimit);
        }
    }

    TEST(RoomProtocolTest, TheTicketOfANewMemberIsAStringOfOneByteUpToTheLimit) {
        const String longest = Repeat('t', RoomLimits::kMaxTicketBytes);
        const String tooLong = Format(R"("{}t")", longest);
        for (const StringView type : {RoomMessageTypes::kCreateRoom, RoomMessageTypes::kJoinRoom}) {
            const String members = type == RoomMessageTypes::kCreateRoom ? R"("game":"g","name":"Bob")" : R"("code":"ABCDE","name":"Bob")";
            const auto ticketOf = [](const std::expected<ClientMessage, ControlError>& parsed) {
                if (const auto* create = As<CreateRoomMessage>(parsed)) {
                    return create->ticket;
                }
                const auto* join = As<JoinRoomMessage>(parsed);
                return join ? join->ticket : String("<refused>");
            };
            EXPECT_EQ(ticketOf(ParseClientMessage(Message(type, members))), "") << type.data();
            EXPECT_EQ(ticketOf(ParseClientMessage(Message(type, Format(R"({},"ticket":"{}")", members, longest)))), longest) << type.data();
            for (const StringView value : {StringView(R"("")"), StringView(tooLong), StringView("5"), StringView("null"), StringView("true"), StringView(R"(["t"])"), StringView("{}")}) {
                EXPECT_EQ(ErrorCodeOfText(Message(type, Format(R"({},"ticket":{})", members, value))), RoomErrors::kBadMessage) << type.data() << " " << String(value).c_str();
            }
        }
    }

    TEST(RoomProtocolTest, AReturnByTokenDoesNotReadATicket) {
        const String tooLong = Format(R"("{}")", Repeat('t', RoomLimits::kMaxTicketBytes + 1));
        for (const StringView value : {StringView(R"("bt1.p.m")"), StringView(R"("")"), StringView("5"), StringView(tooLong)}) {
            const auto parsed = ParseClientMessage(Message("join_room", Format(R"("code":"ABCDE","token":"00112233445566778899aabbccddeeff","ticket":{})", value)));
            const auto* join = As<JoinRoomMessage>(parsed);
            ASSERT_NE(join, nullptr) << String(value).c_str();
            EXPECT_EQ(join->ticket, "");
        }
    }

    TEST(RoomProtocolTest, ListRoomsParsesTheGame) {
        const auto parsed = ParseClientMessage(Message("list_rooms", R"("game":"mahjong")"));
        const auto* message = As<ListRoomsMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->game, "mahjong");
        EXPECT_EQ(SerializeClientMessage(*parsed), R"({"game":"mahjong","type":"list_rooms","v":1})");
        EXPECT_NE(As<ListRoomsMessage>(ParseClientMessage(Message("list_rooms", Format(R"("game":"{}","name":5,"public":"x")", Repeat('g', RoomLimits::kMaxGameNameBytes))))), nullptr);
    }

    TEST(RoomProtocolTest, ListRoomsNeedsAGameOfTheRightSize) {
        const Vector<String> bad = {
            Message("list_rooms"),
            Message("list_rooms", R"("game":"")"),
            Message("list_rooms", Format(R"("game":"{}")", Repeat('g', RoomLimits::kMaxGameNameBytes + 1))),
            Message("list_rooms", R"("game":5)"),
            Message("list_rooms", R"("game":null)"),
            Message("list_rooms", R"("game":["g"])"),
        };
        for (const String& text : bad) {
            EXPECT_EQ(ErrorCodeOfText(text), RoomErrors::kBadMessage) << text.c_str();
        }
    }

    TEST(RoomProtocolTest, TheSizeAndNulRulesApplyToListAndCreateRoom) {
        const String list = Message("list_rooms", R"("game":"g")");
        EXPECT_EQ(ErrorCodeOfText(list, list.size()), "<ok>");
        EXPECT_EQ(ErrorCodeOfText(list, list.size() - 1), RoomErrors::kMessageTooLarge);
        String withNul = list;
        withNul.insert(withNul.size() - 1, 1, '\0');
        EXPECT_EQ(ErrorCodeOfText(withNul), RoomErrors::kBadMessage);
        const String create = Message("create_room", R"("game":"g","name":"Bob","public":true)");
        EXPECT_EQ(ErrorCodeOfText(create, create.size() - 1), RoomErrors::kMessageTooLarge);
        String nulAfter = list;
        nulAfter.append(1, '\0');
        nulAfter.append(kPlainPing.data(), kPlainPing.size());
        EXPECT_EQ(ErrorCodeOfText(nulAfter), RoomErrors::kBadMessage);
    }

    // ---- Client messages: round trip ----------------------------------------------------------------------------------------------

    TEST(RoomProtocolTest, EveryClientMessageRoundTrips) {
        CreateRoomMessage create;
        create.game = "mahjong";
        create.name = "Ann";
        create.options = R"({"rounds":4})";
        CreateRoomMessage publicCreate = create;
        publicCreate.isPublic = true;
        JoinRoomMessage joinByName;
        joinByName.code = "ABCDE";
        joinByName.name = "Bob";
        JoinRoomMessage reconnect;
        reconnect.code = "ABCDE";
        reconnect.token = "00112233445566778899aabbccddeeff";
        ActionMessage action;
        action.version = 12;
        action.action = R"({"type":"play"})";
        CreateRoomMessage signedCreate = create;
        signedCreate.ticket = "bt1.payload.signature";
        JoinRoomMessage signedJoin = joinByName;
        signedJoin.ticket = signedCreate.ticket;

        const Vector<ClientMessage> messages = {
            create,
            publicCreate,
            joinByName,
            reconnect,
            ChooseSeatMessage{2},
            StartMessage{},
            action,
            LeaveMessage{},
            PingMessage{},
            ListRoomsMessage{"mahjong"},
            signedCreate,
            signedJoin,
            GetRecordMessage{"mahjong", String()},
            GetRecordMessage{"mahjong", signedCreate.ticket},
            DeleteAccountMessage{signedCreate.ticket},
        };
        for (const ClientMessage& original : messages) {
            const String text = SerializeClientMessage(original);
            const auto parsed = ParseClientMessage(text);
            ASSERT_TRUE(parsed.has_value()) << text.c_str();
            EXPECT_EQ(parsed->index(), original.index()) << text.c_str();
            EXPECT_EQ(GetClientMessageType(*parsed), GetClientMessageType(original));
            EXPECT_EQ(SerializeClientMessage(*parsed), text);
        }
    }

    TEST(RoomProtocolTest, ClientMessageTypeNames) {
        EXPECT_EQ(GetClientMessageType(CreateRoomMessage{}), "create_room");
        EXPECT_EQ(GetClientMessageType(JoinRoomMessage{}), "join_room");
        EXPECT_EQ(GetClientMessageType(ChooseSeatMessage{}), "choose_seat");
        EXPECT_EQ(GetClientMessageType(StartMessage{}), "start");
        EXPECT_EQ(GetClientMessageType(ActionMessage{}), "action");
        EXPECT_EQ(GetClientMessageType(LeaveMessage{}), "leave");
        EXPECT_EQ(GetClientMessageType(PingMessage{}), "ping");
        EXPECT_EQ(GetClientMessageType(ListRoomsMessage{}), "list_rooms");
        EXPECT_EQ(GetClientMessageType(GetRecordMessage{}), "get_record");
        EXPECT_EQ(GetClientMessageType(DeleteAccountMessage{}), "delete_account");
    }

    // ---- Client messages: malformed input -----------------------------------------------------------------------------------------

    TEST(RoomProtocolTest, MalformedInputGivesTheStableCodeAndNeverAborts) {
        const String bomb = Repeat('[', RoomLimits::kMaxMessageBytes);
        String balancedBomb = Repeat('[', RoomLimits::kMaxMessageBytes / 2);
        balancedBomb.append(RoomLimits::kMaxMessageBytes / 2, ']');
        String bombInsideAMember = R"({"v":1,"type":"ping","x":)";
        const size_t depth = (RoomLimits::kMaxMessageBytes - bombInsideAMember.size() - 1) / 2;
        bombInsideAMember.append(depth, '[');
        bombInsideAMember.append(depth, ']');
        bombInsideAMember.append("}");
        ASSERT_LE(bombInsideAMember.size(), RoomLimits::kMaxMessageBytes);

        const String tooLong = Message("ping", Format(R"("pad":"{}")", Repeat('x', RoomLimits::kMaxMessageBytes)));
        const String invalidUtf8 = Format("{{\"v\":1,\"type\":\"ping\",\"pad\":\"{}\"}}", "\xC3\x28");
        const String overlong = Format("{{\"v\":1,\"type\":\"ping\",\"pad\":\"{}\"}}", "\xC0\xAF");
        const String nulByte = String("{\"v\":1,\"type\":\"ping\"}\0garbage", 24);

        const Vector<BadInput> table = {
            {"empty", "", "bad_message"},
            {"spaces", "   ", "bad_message"},
            {"not json", "hello", "bad_message"},
            {"truncated", R"({"v":1,"type":"ping")", "bad_message"},
            {"trailing garbage", R"({"v":1,"type":"ping"} x)", "bad_message"},
            {"two values", R"({"v":1,"type":"ping"}{"v":1,"type":"ping"})", "bad_message"},
            {"nul after the object", nulByte, "bad_message"},
            {"array", R"([{"v":1,"type":"ping"}])", "bad_message"},
            {"string", R"("ping")", "bad_message"},
            {"number", "1", "bad_message"},
            {"null", "null", "bad_message"},
            {"nesting bomb, unterminated", bomb, "bad_message"},
            {"nesting bomb, balanced", balancedBomb, "bad_message"},
            {"over the limit", tooLong, "message_too_large"},
            {"invalid utf-8", invalidUtf8, "bad_message"},
            {"overlong utf-8", overlong, "bad_message"},
            {"v missing", R"({"type":"ping"})", "bad_message"},
            {"v null", R"({"v":null,"type":"ping"})", "bad_message"},
            {"v string", R"({"v":"1","type":"ping"})", "bad_message"},
            {"v fractional", R"({"v":1.5,"type":"ping"})", "bad_message"},
            {"v float one", R"({"v":1.0,"type":"ping"})", "bad_message"},
            {"v huge", R"({"v":1e300,"type":"ping"})", "bad_message"},
            {"v beyond int64", R"({"v":18446744073709551616,"type":"ping"})", "bad_message"},
            {"v zero", R"({"v":0,"type":"ping"})", "unsupported_version"},
            {"v two", R"({"v":2,"type":"ping"})", "unsupported_version"},
            {"v negative", R"({"v":-1,"type":"ping"})", "unsupported_version"},
            {"type missing", R"({"v":1})", "bad_message"},
            {"type null", R"({"v":1,"type":null})", "bad_message"},
            {"type number", R"({"v":1,"type":5})", "bad_message"},
            {"type unknown", R"({"v":1,"type":"explode"})", "bad_message"},
            {"type empty", R"({"v":1,"type":""})", "bad_message"},
            {"type in other case", R"({"v":1,"type":"PING"})", "bad_message"},
            {"server type from a client", R"({"v":1,"type":"view"})", "bad_message"},
            {"create: game missing", Message("create_room", R"("name":"Ann")"), "bad_message"},
            {"create: game number", Message("create_room", R"("game":5,"name":"Ann")"), "bad_message"},
            {"create: game null", Message("create_room", R"("game":null,"name":"Ann")"), "bad_message"},
            {"create: game empty", Message("create_room", R"("game":"","name":"Ann")"), "bad_message"},
            {"create: game too long", Message("create_room", Format(R"("game":"{}","name":"Ann")", Repeat('g', RoomLimits::kMaxGameNameBytes + 1))), "bad_message"},
            {"create: name missing", Message("create_room", R"("game":"g")"), "bad_message"},
            {"create: name number", Message("create_room", R"("game":"g","name":7)"), "bad_message"},
            {"create: name null", Message("create_room", R"("game":"g","name":null)"), "bad_message"},
            {"create: name object", Message("create_room", R"("game":"g","name":{})"), "bad_message"},
            {"create: name empty", Message("create_room", R"("game":"g","name":"")"), "bad_name"},
            {"create: name spaces", Message("create_room", R"("game":"g","name":"    ")"), "bad_name"},
            {"create: name 25 bytes", Message("create_room", Format(R"("game":"g","name":"{}")", Repeat('n', 25))), "bad_name"},
            {"create: name with a bell", Message("create_room", R"("game":"g","name":"a\u0007b")"), "bad_name"},
            {"create: name with a newline", Message("create_room", R"("game":"g","name":"a\nb")"), "bad_name"},
            {"create: name with a tab at the end", Message("create_room", R"("game":"g","name":"ab\t")"), "bad_name"},
            {"create: name with a nul", Message("create_room", R"("game":"g","name":"a\u0000b")"), "bad_name"},
            {"create: name with DEL", Message("create_room", R"("game":"g","name":"a\u007fb")"), "bad_name"},
            {"create: name with a C1 control", Message("create_room", R"("game":"g","name":"a\u0085b")"), "bad_name"},
            {"create: name with a direction override", Message("create_room", R"("game":"g","name":"a\u202eb")"), "bad_name"},
            {"create: name with a line separator", Message("create_room", R"("game":"g","name":"a\u2028b")"), "bad_name"},
            {"create: name with a zero-width space", Message("create_room", R"("game":"g","name":"a\u200bb")"), "bad_name"},
            {"create: name with a lone surrogate", Message("create_room", R"("game":"g","name":"a\ud800b")"), "bad_message"},
            {"create: name as 13 two-byte characters",
             Message("create_room", Format(R"("game":"g","name":"{}")", "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9")), "bad_name"},
            {"join: code missing", Message("join_room", R"("name":"Bob")"), "bad_message"},
            {"join: code number", Message("join_room", R"("code":12345,"name":"Bob")"), "bad_message"},
            {"join: code null", Message("join_room", R"("code":null,"name":"Bob")"), "bad_message"},
            {"join: neither name nor token", Message("join_room", R"("code":"ABCDE")"), "bad_message"},
            {"join: both name and token", Message("join_room", R"("code":"ABCDE","name":"Bob","token":"0123456789abcdef0123456789abcdef")"), "bad_message"},
            {"join: name null", Message("join_room", R"("code":"ABCDE","name":null)"), "bad_message"},
            {"join: token number", Message("join_room", R"("code":"ABCDE","token":5)"), "bad_message"},
            {"join: code too short", Message("join_room", R"("code":"ABCD","name":"Bob")"), "unknown_room"},
            {"join: code too long", Message("join_room", R"("code":"ABCDEF","name":"Bob")"), "unknown_room"},
            {"join: code with I", Message("join_room", R"("code":"ABCDI","name":"Bob")"), "unknown_room"},
            {"join: code with zero", Message("join_room", R"("code":"ABCD0","name":"Bob")"), "unknown_room"},
            {"join: code empty", Message("join_room", R"("code":"","name":"Bob")"), "unknown_room"},
            {"join: code with a space", Message("join_room", R"("code":"AB CD","name":"Bob")"), "unknown_room"},
            {"join: token too short", Message("join_room", R"("code":"ABCDE","token":"0123")"), "bad_token"},
            {"join: token upper case", Message("join_room", R"("code":"ABCDE","token":"0123456789ABCDEF0123456789ABCDEF")"), "bad_token"},
            {"join: token not hex", Message("join_room", R"("code":"ABCDE","token":"0123456789abcdef0123456789abcdeg")"), "bad_token"},
            {"join: token empty", Message("join_room", R"("code":"ABCDE","token":"")"), "bad_token"},
            {"seat missing", Message("choose_seat"), "bad_message"},
            {"seat string", Message("choose_seat", R"("seat":"3")"), "bad_message"},
            {"seat null", Message("choose_seat", R"("seat":null)"), "bad_message"},
            {"seat fractional", Message("choose_seat", R"("seat":1.5)"), "bad_message"},
            {"seat float integer", Message("choose_seat", R"("seat":2.0)"), "bad_message"},
            {"seat huge", Message("choose_seat", R"("seat":1e30)"), "bad_message"},
            {"seat beyond int64", Message("choose_seat", R"("seat":18446744073709551615)"), "bad_message"},
            {"seat bool", Message("choose_seat", R"("seat":true)"), "bad_message"},
            {"seat array", Message("choose_seat", R"("seat":[1])"), "bad_message"},
            {"action: version missing", Message("action", R"("action":{})"), "bad_message"},
            {"action: version negative", Message("action", R"("version":-1,"action":{})"), "bad_message"},
            {"action: version fractional", Message("action", R"("version":1.5,"action":{})"), "bad_message"},
            {"action: version string", Message("action", R"("version":"3","action":{})"), "bad_message"},
            {"action: version beyond int64", Message("action", R"("version":9223372036854775808,"action":{})"), "bad_message"},
            {"action: action missing", Message("action", R"("version":1)"), "bad_message"},
            {"action: action null", Message("action", R"("version":1,"action":null)"), "bad_message"},
            {"action: action array", Message("action", R"("version":1,"action":[])"), "bad_message"},
            {"action: action string", Message("action", R"("version":1,"action":"play")"), "bad_message"},
        };
        for (const BadInput& input : table) {
            EXPECT_EQ(ErrorCodeOfText(input.text), String(input.code)) << input.label;
        }
        // Nesting is bounded whatever member it is in (see TheNestingDepthIsBounded): `options` and `action` are copied, and that recurses
        EXPECT_EQ(ErrorCodeOfText(bombInsideAMember), "bad_message");
    }

    TEST(RoomProtocolTest, TheNestingDepthIsBounded) {
        // A message of 16 KiB can nest 8000 levels; copying `options` or `action` (the hub keeps the first until the start) recurses once per level on the reader thread
        const auto deep = [](StringView prefix, size_t levels) {
            String text(prefix.data(), prefix.size());
            text.append(levels, '[');
            text.append(levels, ']');
            text += "}}";
            return text;
        };
        // The message object and the member are two levels of their own
        constexpr size_t kOwnLevels = 2;
        const String createPrefix = R"({"v":1,"type":"create_room","game":"demo","name":"Ann","options":{"a":)";
        const String actionPrefix = R"({"v":1,"type":"action","version":1,"action":{"a":)";
        for (const String& prefix : {createPrefix, actionPrefix}) {
            EXPECT_EQ(ErrorCodeOfText(deep(prefix, RoomLimits::kMaxClientJsonDepth - kOwnLevels)), "<ok>") << prefix.c_str();
            EXPECT_EQ(ErrorCodeOfText(deep(prefix, RoomLimits::kMaxClientJsonDepth - kOwnLevels + 1)), "bad_message") << prefix.c_str();
            EXPECT_EQ(ErrorCodeOfText(deep(prefix, 7000)), "bad_message") << prefix.c_str();
        }
        EXPECT_EQ(ErrorCodeOfText(Message("create_room", Format(R"("game":"demo","name":"Ann","options":{{"a":"{}"}})", Repeat('[', 1000)))), "<ok>");
    }

    TEST(RoomProtocolTest, TheSizeLimitIsCheckedBeforeParsing) {
        // Not JSON at all, but over the limit: the size is the answer
        EXPECT_EQ(ErrorCodeOfText(Repeat('x', 100), 99), RoomErrors::kMessageTooLarge);
        EXPECT_EQ(ErrorCodeOfText(Repeat('x', 100), 100), RoomErrors::kBadMessage);
        EXPECT_EQ(ErrorCodeOfText(kPlainPing, kPlainPing.size()), "<ok>");
        EXPECT_EQ(ErrorCodeOfText(kPlainPing, kPlainPing.size() - 1), RoomErrors::kMessageTooLarge);
    }

    TEST(RoomProtocolTest, EveryByteValueAsAMessageNeverAborts) {
        for (int byte = 0; byte < 256; ++byte) {
            const String one(1, static_cast<char>(byte));
            EXPECT_FALSE(ParseClientMessage(one).has_value()) << byte;
            const String inside = Format("{{\"v\":1,\"type\":\"join_room\",\"code\":\"{}\",\"name\":\"{}\"}}", one, one);
            const auto parsedInside = ParseClientMessage(inside);
            EXPECT_TRUE(parsedInside.has_value() || !parsedInside.error().code.empty()) << byte;
        }
        SUCCEED();
    }

    // ---- Names --------------------------------------------------------------------------------------------------------------------

    TEST(RoomProtocolTest, SanitizePlayerNameTrimsAndKeepsPrintableText) {
        EXPECT_EQ(SanitizePlayerName("Ann"), "Ann");
        EXPECT_EQ(SanitizePlayerName("  Ann Lee  "), "Ann Lee");
        EXPECT_EQ(SanitizePlayerName("\xD0\x90\xD0\xBD\xD1\x8F"), "\xD0\x90\xD0\xBD\xD1\x8F");  // Cyrillic, 6 bytes
        EXPECT_EQ(SanitizePlayerName(Repeat('a', RoomLimits::kMaxNameBytes)), Repeat('a', RoomLimits::kMaxNameBytes));
        EXPECT_EQ(SanitizePlayerName(Format("  {}  ", Repeat('a', RoomLimits::kMaxNameBytes))), Repeat('a', RoomLimits::kMaxNameBytes));
        EXPECT_EQ(SanitizePlayerName("a"), "a");
    }

    TEST(RoomProtocolTest, SanitizePlayerNameRefusesEveryFormatCharacter) {
        for (const char* formatCharacter : {"\xC2\xAD", "\xD8\x9C", "\xE1\xA0\x8E", "\xE2\x81\xA0", "\xE2\x81\xA4", "\xE2\x81\xA6", "\xEF\xBF\xB9", "\xF3\xA0\x80\x81", "\xF3\xA0\x81\xBF"}) {
            EXPECT_FALSE(SanitizePlayerName(Format("An{}n", formatCharacter)).has_value()) << formatCharacter;
        }
    }

    TEST(RoomProtocolTest, SanitizePlayerNameRefusesANameThatShowsNothing) {
        for (const char* blank : {"\xC2\xA0", "\xE3\x80\x80", "\xE3\x85\xA4", "\xE2\xA0\x80", "\xEF\xBE\xA0", " \xC2\xA0 \xE3\x80\x80"}) {
            EXPECT_FALSE(SanitizePlayerName(blank).has_value()) << blank;
        }
        EXPECT_EQ(SanitizePlayerName("Ann\xC2\xA0Lee"), "Ann\xC2\xA0Lee") << "a blank between visible characters is a name";
        EXPECT_TRUE(SanitizePlayerName("\xE2\x9D\xA4\xEF\xB8\x8F").has_value()) << "an emoji with its variation selector";
    }

    TEST(RoomProtocolTest, SanitizePlayerNameRefusesWhatCannotBeAName) {
        EXPECT_FALSE(SanitizePlayerName("").has_value());
        EXPECT_FALSE(SanitizePlayerName("   ").has_value());
        EXPECT_FALSE(SanitizePlayerName(Repeat('a', RoomLimits::kMaxNameBytes + 1)).has_value());
        EXPECT_FALSE(SanitizePlayerName("a\tb").has_value());
        EXPECT_FALSE(SanitizePlayerName("\tab").has_value());
        EXPECT_FALSE(SanitizePlayerName(StringView("a\0b", 3)).has_value());
        // Invalid UTF-8: a lone continuation byte, a truncated sequence, an overlong form, a surrogate, a value above U+10FFFF
        EXPECT_FALSE(SanitizePlayerName("\x80").has_value());
        EXPECT_FALSE(SanitizePlayerName("ab\xC3").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xC3\x28").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xC0\xAF").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xE0\x80\xAF").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xED\xA0\x80").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xF4\x90\x80\x80").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xF8\x88\x80\x80\x80").has_value());
        EXPECT_FALSE(SanitizePlayerName("\xFF").has_value());
        // A four-byte character that is allowed
        EXPECT_TRUE(SanitizePlayerName("\xF0\x9F\x98\x80").has_value());
    }

    // ---- Server messages ----------------------------------------------------------------------------------------------------------

    TEST(RoomProtocolTest, JoinedMessage) {
        const JsonDoc message(MakeJoinedMessage("ABCDE", 3, "00112233445566778899aabbccddeeff", 2, true));
        EXPECT_EQ(GetParamInt(message.Root(), "v"), 1);
        EXPECT_EQ(GetParamString(message.Root(), "type"), "joined");
        EXPECT_EQ(GetParamString(message.Root(), "room"), "ABCDE");
        EXPECT_EQ(GetParamInt(message.Root(), "player"), 3);
        EXPECT_EQ(GetParamString(message.Root(), "token"), "00112233445566778899aabbccddeeff");
        EXPECT_EQ(GetParamInt(message.Root(), "seat"), 2);
        EXPECT_EQ(GetParamBool(message.Root(), "host"), true);
    }

    TEST(RoomProtocolTest, LobbyMessage) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = "fake";
        lobby.phase = RoomPhase::Lobby;
        lobby.hostSeat = 0;
        lobby.seats.push_back(LobbySeat{0, SeatKind::Human, "Ann", true});
        lobby.seats.push_back(LobbySeat{1, SeatKind::Human, "Bob", false});
        lobby.seats.push_back(LobbySeat{2, SeatKind::Computer, "ignored", true});
        lobby.seats.push_back(LobbySeat{3, SeatKind::Empty, {}, false});

        const JsonDoc message(MakeLobbyMessage(lobby));
        EXPECT_EQ(GetParamString(message.Root(), "type"), "lobby");
        EXPECT_EQ(GetParamString(message.Root(), "room"), "ABCDE");
        EXPECT_EQ(GetParamString(message.Root(), "game"), "fake");
        EXPECT_EQ(GetParamString(message.Root(), "phase"), "lobby");
        EXPECT_EQ(GetParamInt(message.Root(), "host"), 0);
        const Optional<JsonView> seats = FindParam(message.Root(), "seats");
        ASSERT_TRUE(seats.has_value());
        ASSERT_TRUE(seats->IsArray());
        ASSERT_EQ(seats->Size(), 4u);

        const JsonView ann = ItemAt(*seats, 0);
        EXPECT_EQ(GetParamString(ann, "kind"), "human");
        EXPECT_EQ(GetParamString(ann, "name"), "Ann");
        EXPECT_EQ(GetParamBool(ann, "connected"), true);
        const JsonView bob = ItemAt(*seats, 1);
        EXPECT_EQ(GetParamBool(bob, "connected"), false);
        const JsonView computer = ItemAt(*seats, 2);
        EXPECT_EQ(GetParamString(computer, "kind"), "computer");
        EXPECT_FALSE(FindParam(computer, "name").has_value());
        EXPECT_FALSE(FindParam(computer, "connected").has_value());
        const JsonView empty = ItemAt(*seats, 3);
        EXPECT_EQ(GetParamString(empty, "kind"), "empty");
        EXPECT_EQ(GetParamInt(empty, "seat"), 3);
        EXPECT_FALSE(FindParam(empty, "name").has_value());
    }

    TEST(RoomProtocolTest, LobbyPhasesAndNoHost) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = "fake";
        lobby.hostSeat = -1;
        for (const auto& [phase, name] :
             {Pair<RoomPhase, const char*>{RoomPhase::Lobby, "lobby"}, Pair<RoomPhase, const char*>{RoomPhase::Playing, "playing"}, Pair<RoomPhase, const char*>{RoomPhase::Finished, "finished"}}) {
            lobby.phase = phase;
            const JsonDoc message(MakeLobbyMessage(lobby));
            EXPECT_EQ(GetParamString(message.Root(), "phase"), String(name));
            EXPECT_EQ(GetParamInt(message.Root(), "host"), -1);
        }
    }

    TEST(RoomProtocolTest, LobbyWithAnInvalidUtf8NameStillParses) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = "fake";
        lobby.seats.push_back(LobbySeat{0, SeatKind::Human, "bad\xC3\x28name", true});
        const String text = MakeLobbyMessage(lobby);
        const JsonDoc parsed(text);
        ASSERT_TRUE(parsed.IsParsed()) << text.c_str();
        const Optional<JsonView> seats = FindParam(parsed.Root(), "seats");
        ASSERT_TRUE(seats.has_value());
        ASSERT_EQ(seats->Size(), 1u);
        EXPECT_TRUE(GetParamString(ItemAt(*seats, 0), "name").has_value());
    }

    TEST(RoomProtocolTest, ViewMessage) {
        const JsonDoc message(MakeViewMessage("ABCDE", 1, 42, false, R"({"turn":1})", R"([{"type":"play"}])"));
        EXPECT_EQ(GetParamString(message.Root(), "type"), "view");
        EXPECT_EQ(GetParamString(message.Root(), "room"), "ABCDE");
        EXPECT_EQ(GetParamInt(message.Root(), "seat"), 1);
        EXPECT_EQ(GetParamInt(message.Root(), "version"), 42);
        EXPECT_EQ(GetParamBool(message.Root(), "finished"), false);
        const Optional<JsonView> viewMember = FindParam(message.Root(), "view");
        ASSERT_TRUE(viewMember.has_value());
        EXPECT_EQ(GetParamInt(*viewMember, "turn"), 1);
        const Optional<JsonView> actionsMember = FindParam(message.Root(), "actions");
        ASSERT_TRUE(actionsMember.has_value());
        ASSERT_TRUE(actionsMember->IsArray());
        EXPECT_EQ(actionsMember->Size(), 1u);
    }

    TEST(RoomProtocolTest, ErrorMessage) {
        const JsonDoc plain(MakeErrorMessage("bad_message", "nope"));
        EXPECT_EQ(GetParamString(plain.Root(), "type"), "error");
        EXPECT_EQ(GetParamString(plain.Root(), "code"), "bad_message");
        EXPECT_EQ(GetParamString(plain.Root(), "message"), "nope");
        EXPECT_FALSE(FindParam(plain.Root(), "ref").has_value());

        const JsonDoc withRef(MakeErrorMessage("not_host", "only the host starts", "start"));
        EXPECT_EQ(GetParamString(withRef.Root(), "ref"), "start");
    }

    TEST(RoomProtocolTest, LeftAndPong) {
        const JsonDoc left(MakeLeftMessage("replaced"));
        EXPECT_EQ(GetParamString(left.Root(), "type"), "left");
        EXPECT_EQ(GetParamString(left.Root(), "reason"), "replaced");
        EXPECT_EQ(GetParamInt(left.Root(), "v"), 1);

        const JsonDoc pong(MakePongMessage());
        EXPECT_EQ(GetParamString(pong.Root(), "type"), "pong");
        EXPECT_EQ(GetParamInt(pong.Root(), "v"), 1);
    }

    TEST(RoomProtocolTest, EveryServerMessageCarriesTheVersionAndAType) {
        const Vector<String> messages = {
            MakeJoinedMessage("ABCDE", 1, "t", 0, false),
            MakeLobbyMessage(LobbySnapshot{}),
            MakeViewMessage("ABCDE", 0, 0, false, "{}", "[]"),
            MakeErrorMessage("x", "y"),
            MakeLeftMessage("z"),
            MakePongMessage(),
            MakeRoomListMessage(RoomListMessage{}),
        };
        for (const String& text : messages) {
            const JsonDoc message(text);
            EXPECT_EQ(GetParamInt(message.Root(), "v"), kRoomProtocolVersion) << text.c_str();
            EXPECT_TRUE(GetParamString(message.Root(), "type").has_value()) << text.c_str();
        }
    }

    TEST(RoomProtocolTest, ServerMessageStaysInsideTheLimitForAFullLobby) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = Repeat('g', RoomLimits::kMaxGameNameBytes);
        for (int seat = 0; seat < 8; ++seat) {
            lobby.seats.push_back(LobbySeat{seat, SeatKind::Human, Repeat('n', RoomLimits::kMaxNameBytes), true});
        }
        EXPECT_LT(MakeLobbyMessage(lobby).size(), RoomLimits::kMaxMessageBytes);
    }

    // ---- Server messages read by a client -----------------------------------------------------------------------------------------

    namespace {

        constexpr StringView kToken = "00112233445566778899aabbccddeeff";

        template <typename T>
        const T* ServerAs(const std::expected<ServerMessage, ControlError>& parsed) {
            if (!parsed) {
                return nullptr;
            }
            return std::get_if<T>(&*parsed);
        }

        String ServerErrorCodeOf(StringView text, size_t maxBytes = RoomLimits::kMaxServerMessageBytes) {
            const auto parsed = ParseServerMessage(text, maxBytes);
            return parsed ? String("<ok>") : parsed.error().code;
        }

        /// A `lobby` message with @p members as the JSON text of its members (no braces)
        String LobbyWith(StringView members) {
            return Message("lobby", members);
        }

        constexpr StringView kGoodLobbyMembers = R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[])";

    }  // namespace

    TEST(RoomProtocolTest, ParseServerMessageReadsJoined) {
        const auto parsed = ParseServerMessage(MakeJoinedMessage("ABCDE", 3, kToken, 2, true));
        const auto* joined = ServerAs<JoinedMessage>(parsed);
        ASSERT_NE(joined, nullptr);
        EXPECT_EQ(joined->room, "ABCDE");
        EXPECT_EQ(joined->player, 3u);
        EXPECT_EQ(joined->token, kToken);
        EXPECT_EQ(joined->seat, 2);
        EXPECT_TRUE(joined->host);
        EXPECT_EQ(GetServerMessageType(*parsed), "joined");
    }

    TEST(RoomProtocolTest, TheAccountFlagOfAServerMessageIsFalseWhenAbsentAndMustBeABoolean) {
        const auto joinedWith = [](StringView member) { return Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":0,"host":false{})", kToken, member)); };
        const auto seatWith = [](StringView members) { return LobbyWith(Format(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{{"seat":0,{}}}])", members)); };
        constexpr StringView kHuman = R"("kind":"human","name":"Ann","connected":true)";

        const auto joinedAccountIs = [&](StringView member) {
            const auto parsed = ParseServerMessage(joinedWith(member));
            const auto* joined = ServerAs<JoinedMessage>(parsed);
            return joined ? Optional<bool>(joined->account) : std::nullopt;
        };
        const auto seatAccountIs = [&](StringView members) {
            const auto parsed = ParseServerMessage(seatWith(members));
            const auto* lobby = ServerAs<LobbyMessage>(parsed);
            return lobby && lobby->seats.size() == 1 ? Optional<bool>(lobby->seats[0].account) : std::nullopt;
        };
        EXPECT_EQ(joinedAccountIs(""), Optional<bool>(false));
        EXPECT_EQ(joinedAccountIs(R"(,"account":false)"), Optional<bool>(false));
        EXPECT_EQ(joinedAccountIs(R"(,"account":true)"), Optional<bool>(true));
        EXPECT_EQ(seatAccountIs(kHuman), Optional<bool>(false));
        EXPECT_EQ(seatAccountIs(Format(R"({},"account":true)", kHuman)), Optional<bool>(true));
        for (const StringView value : {"1", R"("true")", "null", "{}"}) {
            EXPECT_EQ(ServerErrorCodeOf(joinedWith(Format(R"(,"account":{})", value))), RoomErrors::kBadMessage) << value.data();
            EXPECT_EQ(ServerErrorCodeOf(seatWith(Format(R"({},"account":{})", kHuman, value))), RoomErrors::kBadMessage) << value.data();
        }
        // Only a human seat has the member: on another seat it is one the reader does not know
        EXPECT_EQ(seatAccountIs(R"("kind":"computer","account":true)"), Optional<bool>(false));
        EXPECT_EQ(seatAccountIs(R"("kind":"empty","account":5)"), Optional<bool>(false));
    }

    TEST(RoomProtocolTest, ParseServerMessageReadsALobbyWithAllThreeSeatKinds) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = "fake";
        lobby.phase = RoomPhase::Playing;
        lobby.hostSeat = 1;
        lobby.seats.push_back(LobbySeat{0, SeatKind::Computer, {}, false});
        lobby.seats.push_back(LobbySeat{1, SeatKind::Human, "Ann", true});
        lobby.seats.push_back(LobbySeat{2, SeatKind::Human, "Bob", false});
        lobby.seats.push_back(LobbySeat{3, SeatKind::Empty, {}, false});

        const auto parsed = ParseServerMessage(MakeLobbyMessage(lobby));
        const auto* read = ServerAs<LobbyMessage>(parsed);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(read->room, "ABCDE");
        EXPECT_EQ(read->game, "fake");
        EXPECT_EQ(read->phase, RoomPhase::Playing);
        EXPECT_EQ(read->hostSeat, 1);
        ASSERT_EQ(read->seats.size(), 4u);
        EXPECT_EQ(read->seats[0].kind, SeatKind::Computer);
        EXPECT_EQ(read->seats[1].kind, SeatKind::Human);
        EXPECT_EQ(read->seats[1].name, "Ann");
        EXPECT_TRUE(read->seats[1].connected);
        EXPECT_EQ(read->seats[2].name, "Bob");
        EXPECT_FALSE(read->seats[2].connected);
        EXPECT_EQ(read->seats[3].kind, SeatKind::Empty);
        EXPECT_EQ(read->seats[3].seat, 3);
        EXPECT_EQ(MakeLobbyMessage(*read), MakeLobbyMessage(lobby));
        EXPECT_EQ(GetServerMessageType(*parsed), "lobby");
    }

    TEST(RoomProtocolTest, TheOptionsOfALobbyAreWrittenWhenThereAreAnyAndReadBackAsBooleansAndIntegers) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = "fake";
        lobby.seats.push_back(LobbySeat{0, SeatKind::Human, "Ann", true});
        EXPECT_FALSE(FindParam(JsonDoc(MakeLobbyMessage(lobby)).Root(), "options").has_value());

        lobby.options = R"({"hands":8,"hintsAllowed":true})";
        const auto parsed = ParseServerMessage(MakeLobbyMessage(lobby));
        const auto* read = ServerAs<LobbyMessage>(parsed);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(read->options, lobby.options);
        EXPECT_EQ(MakeLobbyMessage(*read), MakeLobbyMessage(lobby));

        // A reader keeps only booleans and integers; options that are not an object are a bad message
        const String mixed = R"({"v":1,"type":"lobby","room":"ABCDE","game":"fake","phase":"lobby","host":0,"seats":[],"options":{"a":true,"b":2,"c":"text","d":1.5,"e":[1]}})";
        const auto mixedParsed = ParseServerMessage(mixed);
        const auto* kept = ServerAs<LobbyMessage>(mixedParsed);
        ASSERT_NE(kept, nullptr);
        EXPECT_EQ(kept->options, R"({"a":true,"b":2})");
        // A server may write them in any order and with an escaped name: a reader keeps them alphabetical, from the decoded names
        const String shuffled = R"({"v":1,"type":"lobby","room":"ABCDE","game":"fake","phase":"lobby","host":0,"seats":[],"options":{"z":1,"\u0061":true,"m":-5}})";
        const auto shuffledParsed = ParseServerMessage(shuffled);
        const auto* sorted = ServerAs<LobbyMessage>(shuffledParsed);
        ASSERT_NE(sorted, nullptr);
        EXPECT_EQ(sorted->options, R"({"a":true,"m":-5,"z":1})");
        const String notAnObject = R"({"v":1,"type":"lobby","room":"ABCDE","game":"fake","phase":"lobby","host":0,"seats":[],"options":[1]})";
        EXPECT_FALSE(ParseServerMessage(notAnObject).has_value());
    }

    TEST(RoomProtocolTest, ParseServerMessageReadsEveryPhaseAndNoHost) {
        for (const RoomPhase phase : {RoomPhase::Lobby, RoomPhase::Playing, RoomPhase::Finished}) {
            LobbySnapshot lobby;
            lobby.room = "ABCDE";
            lobby.game = "fake";
            lobby.phase = phase;
            lobby.hostSeat = -1;
            const auto parsed = ParseServerMessage(MakeLobbyMessage(lobby));
            const auto* read = ServerAs<LobbyMessage>(parsed);
            ASSERT_NE(read, nullptr);
            EXPECT_EQ(read->phase, phase);
            EXPECT_EQ(read->hostSeat, -1);
        }
    }

    TEST(RoomProtocolTest, ParseServerMessageReadsAViewWithNestedViewAndActions) {
        constexpr StringView kView = R"({"hand":[1,2,3],"table":{"top":{"card":7}}})";
        constexpr StringView kActions = R"([{"card":2,"type":"play"}])";

        const auto parsed = ParseServerMessage(MakeViewMessage("ABCDE", 1, 42, true, kView, kActions));
        const auto* read = ServerAs<ViewMessage>(parsed);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(read->room, "ABCDE");
        EXPECT_EQ(read->seat, 1);
        EXPECT_EQ(read->version, 42u);
        EXPECT_TRUE(read->finished);
        EXPECT_EQ(read->view, kView);
        EXPECT_EQ(read->actions, kActions);
        EXPECT_EQ(GetServerMessageType(*parsed), "view");
    }

    TEST(RoomProtocolTest, AViewIsKeptAsCompactTextOfTheServersValuesInTheirOrder) {
        const auto parsed =
            ParseServerMessage(R"({ "v" : 1, "type" : "view", "room" : "ABCDE", "seat" : 0, "version" : 1, "finished" : false, "view" : { "z" : [ 1, "a\"b" ], "a" : { } }, "actions" : [ ] })");
        const auto* read = ServerAs<ViewMessage>(parsed);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(read->view, R"({"z":[1,"a\"b"],"a":{}})");
        EXPECT_EQ(read->actions, "[]");
    }

    TEST(RoomProtocolTest, AViewTakesAnyValueAsViewButOnlyAnArrayAsActions) {
        for (const StringView view : {StringView("5"), StringView("[1]"), StringView("null"), StringView(R"("x")")}) {
            const auto parsed = ParseServerMessage(MakeViewMessage("ABCDE", 0, 1, false, view, "[]"));
            const auto* read = ServerAs<ViewMessage>(parsed);
            ASSERT_NE(read, nullptr) << view.data();
            EXPECT_EQ(read->view, view);
        }
        const auto parsed = ParseServerMessage(MakeViewMessage("ABCDE", 0, 1, false, "{}", R"([{"a":1},{"b":2}])"));
        const auto* read = ServerAs<ViewMessage>(parsed);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(read->actions, R"([{"a":1},{"b":2}])");
    }

    TEST(RoomProtocolTest, TheTimeLeftOfAViewIsOptionalAndBoundedByTheLongestTurnLimit) {
        const auto without = ParseServerMessage(MakeViewMessage("ABCDE", 0, 1, false, "{}", "[]"));
        const auto* plain = ServerAs<ViewMessage>(without);
        ASSERT_NE(plain, nullptr);
        EXPECT_FALSE(plain->timeLeft.has_value());

        const std::chrono::milliseconds longest = RoomLimits::kMaxTurnLimit;
        for (const std::chrono::milliseconds left : {std::chrono::milliseconds(0), longest}) {
            const auto parsed = ParseServerMessage(MakeViewMessage("ABCDE", 0, 1, false, "{}", "[]", left));
            const auto* read = ServerAs<ViewMessage>(parsed);
            ASSERT_NE(read, nullptr);
            EXPECT_EQ(read->timeLeft, Optional<std::chrono::milliseconds>(left));
        }

        const String tooLong = Format("{}", longest.count() + 1);
        for (const StringView value : {StringView("-1"), StringView(tooLong.c_str()), StringView("1.5"), StringView("\"100\""), StringView("true"), StringView("null")}) {
            const String text = Message("view", Format(R"("room":"ABCDE","seat":0,"version":1,"finished":false,"view":{{}},"actions":[],"timeLeftMs":{})", value));
            EXPECT_EQ(ServerErrorCodeOf(text), String("bad_message")) << String(value).c_str();
        }
    }

    TEST(RoomProtocolTest, ParseServerMessageReadsErrorsWithAndWithoutRef) {
        const auto plain = ParseServerMessage(MakeErrorMessage("bad_message", "nope"));
        const auto* plainError = ServerAs<ErrorMessage>(plain);
        ASSERT_NE(plainError, nullptr);
        EXPECT_EQ(plainError->code, "bad_message");
        EXPECT_EQ(plainError->message, "nope");
        EXPECT_TRUE(plainError->ref.empty());

        const auto withRef = ParseServerMessage(MakeErrorMessage("not_host", "only the host starts", "start"));
        const auto* refError = ServerAs<ErrorMessage>(withRef);
        ASSERT_NE(refError, nullptr);
        EXPECT_EQ(refError->ref, "start");
    }

    TEST(RoomProtocolTest, ParseServerMessageReadsLeftAndPong) {
        const auto left = ParseServerMessage(MakeLeftMessage("replaced"));
        const auto* leftMessage = ServerAs<LeftMessage>(left);
        ASSERT_NE(leftMessage, nullptr);
        EXPECT_EQ(leftMessage->reason, "replaced");

        const auto pong = ParseServerMessage(MakePongMessage());
        EXPECT_NE(ServerAs<PongMessage>(pong), nullptr);
        EXPECT_EQ(GetServerMessageType(*pong), "pong");
    }

    TEST(RoomProtocolTest, ParseServerMessageIgnoresUnknownMembersAndTypes) {
        const auto joined = ParseServerMessage(Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":0,"host":false,"extra":[1,{{}}])", kToken)));
        EXPECT_NE(ServerAs<JoinedMessage>(joined), nullptr);

        const auto unknown = ParseServerMessage(Message("emote", R"("who":3)"));
        const auto* unknownMessage = ServerAs<UnknownServerMessage>(unknown);
        ASSERT_NE(unknownMessage, nullptr);
        EXPECT_EQ(unknownMessage->type, "emote");
        EXPECT_EQ(GetServerMessageType(*unknown), "emote");

        // A client's type from the server is only unknown to a client
        EXPECT_NE(ServerAs<UnknownServerMessage>(ParseServerMessage(kPlainPing)), nullptr);
    }

    TEST(RoomProtocolTest, ParseServerMessageRefusesWhatIsNotAWellFormedMessage) {
        const String goodJoined = Format(R"("room":"ABCDE","player":1,"token":"{}","seat":0,"host":false)", kToken);
        const String goodView = R"("room":"ABCDE","seat":0,"version":1,"finished":false,"view":{},"actions":[])";
        const String bomb = Repeat('[', RoomLimits::kMaxServerMessageBytes);
        String balancedBomb = Repeat('[', RoomLimits::kMaxServerMessageBytes / 2);
        balancedBomb.append(RoomLimits::kMaxServerMessageBytes / 2, ']');
        const String nulByte = String("{\"v\":1,\"type\":\"pong\"}\0garbage", 24);
        const String invalidUtf8 = Format("{{\"v\":1,\"type\":\"left\",\"reason\":\"{}\"}}", "\xC3\x28");
        // Valid JSON in the size limit, nested far deeper than a game's view is: the copy of "view" or "actions" would recurse
        const size_t bombDepth = (RoomLimits::kMaxServerMessageBytes - 256) / 2;
        const auto bombIn = [&](StringView member, size_t levels) {
            String open = Repeat('[', levels);
            open.append(levels, ']');
            const String others = member == "view" ? R"("actions":[])" : R"("view":{})";
            return Message("view", Format(R"("room":"ABCDE","seat":0,"version":1,"finished":false,{},"{}":{})", others, member, open));
        };
        const String bombInsideView = bombIn("view", bombDepth);
        const String bombInsideActions = bombIn("actions", bombDepth);
        const String justOverTheDepth = bombIn("view", RoomLimits::kMaxServerJsonDepth);

        const Vector<BadInput> table = {
            {"empty", "", "bad_message"},
            {"not json", "hello", "bad_message"},
            {"truncated", R"({"v":1,"type":"pong")", "bad_message"},
            {"two values", R"({"v":1,"type":"pong"}{"v":1,"type":"pong"})", "bad_message"},
            {"nul after the object", nulByte, "bad_message"},
            {"invalid utf-8", invalidUtf8, "bad_message"},
            {"array", R"([{"v":1,"type":"pong"}])", "bad_message"},
            {"null", "null", "bad_message"},
            {"nesting bomb", bomb, "bad_message"},
            {"nesting bomb, balanced", balancedBomb, "bad_message"},
            {"nesting bomb inside view", bombInsideView, "bad_message"},
            {"nesting bomb inside actions", bombInsideActions, "bad_message"},
            {"one level over the depth bound", justOverTheDepth, "bad_message"},
            {"v missing", R"({"type":"pong"})", "bad_message"},
            {"v string", R"({"v":"1","type":"pong"})", "bad_message"},
            {"v fractional", R"({"v":1.5,"type":"pong"})", "bad_message"},
            {"v huge", R"({"v":1e300,"type":"pong"})", "bad_message"},
            {"v beyond int64", R"({"v":18446744073709551616,"type":"pong"})", "bad_message"},
            {"v two", R"({"v":2,"type":"pong"})", "unsupported_version"},
            {"v zero", R"({"v":0,"type":"pong"})", "unsupported_version"},
            {"type missing", R"({"v":1})", "bad_message"},
            {"type number", R"({"v":1,"type":5})", "bad_message"},
            {"type null", R"({"v":1,"type":null})", "bad_message"},
            {"joined: room missing", Message("joined", Format(R"("player":1,"token":"{}","seat":0,"host":false)", kToken)), "bad_message"},
            {"joined: room number", Message("joined", Format(R"("room":5,"player":1,"token":"{}","seat":0,"host":false)", kToken)), "bad_message"},
            {"joined: player fractional", Message("joined", Format(R"("room":"ABCDE","player":1.5,"token":"{}","seat":0,"host":false)", kToken)), "bad_message"},
            {"joined: player negative", Message("joined", Format(R"("room":"ABCDE","player":-1,"token":"{}","seat":0,"host":false)", kToken)), "bad_message"},
            {"joined: player over 32 bits", Message("joined", Format(R"("room":"ABCDE","player":4294967296,"token":"{}","seat":0,"host":false)", kToken)), "bad_message"},
            {"joined: token missing", Message("joined", R"("room":"ABCDE","player":1,"seat":0,"host":false)"), "bad_message"},
            {"joined: token short", Message("joined", R"("room":"ABCDE","player":1,"token":"0123","seat":0,"host":false)"), "bad_message"},
            {"joined: token upper case", Message("joined", R"("room":"ABCDE","player":1,"token":"0123456789ABCDEF0123456789ABCDEF","seat":0,"host":false)"), "bad_message"},
            {"joined: seat negative", Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":-1,"host":false)", kToken)), "bad_message"},
            {"joined: seat huge", Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":1e30,"host":false)", kToken)), "bad_message"},
            {"joined: seat over int", Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":2147483648,"host":false)", kToken)), "bad_message"},
            {"joined: host missing", Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":0)", kToken)), "bad_message"},
            {"joined: host number", Message("joined", Format(R"("room":"ABCDE","player":1,"token":"{}","seat":0,"host":1)", kToken)), "bad_message"},
            {"lobby: room missing", LobbyWith(R"("game":"g","phase":"lobby","host":0,"seats":[])"), "bad_message"},
            {"lobby: game missing", LobbyWith(R"("room":"ABCDE","phase":"lobby","host":0,"seats":[])"), "bad_message"},
            {"lobby: phase missing", LobbyWith(R"("room":"ABCDE","game":"g","host":0,"seats":[])"), "bad_message"},
            {"lobby: phase unknown", LobbyWith(R"("room":"ABCDE","game":"g","phase":"paused","host":0,"seats":[])"), "bad_message"},
            {"lobby: phase in other case", LobbyWith(R"("room":"ABCDE","game":"g","phase":"Lobby","host":0,"seats":[])"), "bad_message"},
            {"lobby: phase number", LobbyWith(R"("room":"ABCDE","game":"g","phase":1,"host":0,"seats":[])"), "bad_message"},
            {"lobby: host below -1", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":-2,"seats":[])"), "bad_message"},
            {"lobby: host fractional", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0.5,"seats":[])"), "bad_message"},
            {"lobby: seats missing", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0)"), "bad_message"},
            {"lobby: seats object", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":{})"), "bad_message"},
            {"lobby: seat is a number", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[1])"), "bad_message"},
            {"lobby: seat kind unknown", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0,"kind":"robot"}])"), "bad_message"},
            {"lobby: seat kind missing", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0}])"), "bad_message"},
            {"lobby: seat index fractional", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0.5,"kind":"empty"}])"), "bad_message"},
            {"lobby: seat index negative", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":-1,"kind":"empty"}])"), "bad_message"},
            {"lobby: human without a name", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0,"kind":"human","connected":true}])"), "bad_message"},
            {"lobby: human without connected", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0,"kind":"human","name":"Ann"}])"), "bad_message"},
            {"lobby: human name number", LobbyWith(R"("room":"ABCDE","game":"g","phase":"lobby","host":0,"seats":[{"seat":0,"kind":"human","name":7,"connected":true}])"), "bad_message"},
            {"view: room missing", Message("view", R"("seat":0,"version":1,"finished":false,"view":{},"actions":[])"), "bad_message"},
            {"view: seat string", Message("view", R"("room":"ABCDE","seat":"0","version":1,"finished":false,"view":{},"actions":[])"), "bad_message"},
            {"view: version missing", Message("view", R"("room":"ABCDE","seat":0,"finished":false,"view":{},"actions":[])"), "bad_message"},
            {"view: version negative", Message("view", R"("room":"ABCDE","seat":0,"version":-1,"finished":false,"view":{},"actions":[])"), "bad_message"},
            {"view: version fractional", Message("view", R"("room":"ABCDE","seat":0,"version":1.5,"finished":false,"view":{},"actions":[])"), "bad_message"},
            {"view: version beyond int64", Message("view", R"("room":"ABCDE","seat":0,"version":9223372036854775808,"finished":false,"view":{},"actions":[])"), "bad_message"},
            {"view: finished string", Message("view", R"("room":"ABCDE","seat":0,"version":1,"finished":"no","view":{},"actions":[])"), "bad_message"},
            {"view: view missing", Message("view", R"("room":"ABCDE","seat":0,"version":1,"finished":false,"actions":[])"), "bad_message"},
            {"view: actions number", Message("view", R"("room":"ABCDE","seat":0,"version":1,"finished":false,"view":{},"actions":5)"), "bad_message"},
            {"view: actions object", Message("view", R"("room":"ABCDE","seat":0,"version":1,"finished":false,"view":{},"actions":{})"), "bad_message"},
            {"view: actions string", Message("view", R"("room":"ABCDE","seat":0,"version":1,"finished":false,"view":{},"actions":"x")"), "bad_message"},
            {"view: actions missing", Message("view", R"("room":"ABCDE","seat":0,"version":1,"finished":false,"view":{})"), "bad_message"},
            {"error: code missing", Message("error", R"("message":"x")"), "bad_message"},
            {"error: code number", Message("error", R"("code":5,"message":"x")"), "bad_message"},
            {"error: message missing", Message("error", R"("code":"x")"), "bad_message"},
            {"error: ref number", Message("error", R"("code":"x","message":"y","ref":3)"), "bad_message"},
            {"left: reason missing", Message("left"), "bad_message"},
            {"left: reason number", Message("left", R"("reason":1)"), "bad_message"},
        };
        for (const BadInput& input : table) {
            EXPECT_EQ(ServerErrorCodeOf(input.text), String(input.code)) << input.label;
        }
        EXPECT_EQ(ServerErrorCodeOf(Message("joined", goodJoined)), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(Message("view", goodView)), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(LobbyWith(kGoodLobbyMembers)), "<ok>");
        // The bound counts the message object too: a view that nests to exactly the bound is read
        EXPECT_EQ(ServerErrorCodeOf(bombIn("view", RoomLimits::kMaxServerJsonDepth - 1)), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(bombIn("actions", RoomLimits::kMaxServerJsonDepth - 1)), "<ok>");
    }

    TEST(RoomProtocolTest, ParseServerMessageBoundsTheSeatsOfALobby) {
        String seats = "[";
        for (size_t seat = 0; seat <= RoomLimits::kMaxLobbySeats; ++seat) {
            seats.append(seat == 0 ? "" : ",");
            seats.append(Format(R"({{"seat":{},"kind":"empty"}})", seat));
        }
        seats.append("]");
        EXPECT_EQ(ServerErrorCodeOf(LobbyWith(Format(R"("room":"ABCDE","game":"g","phase":"lobby","host":-1,"seats":{})", seats))), "bad_message");
    }

    TEST(RoomProtocolTest, ParseServerMessageChecksTheSizeFirst) {
        const String pong = MakePongMessage();
        EXPECT_EQ(ServerErrorCodeOf(pong, pong.size()), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(pong, pong.size() - 1), RoomErrors::kMessageTooLarge);
        EXPECT_EQ(ServerErrorCodeOf(Repeat('x', RoomLimits::kMaxServerMessageBytes + 1)), RoomErrors::kMessageTooLarge);
        String big = Message("pong", Format(R"("pad":"{}")", ""));
        big.erase(big.size() - 1);
        big.append(R"(,"pad":")");
        const size_t padding = RoomLimits::kMaxServerMessageBytes - big.size() - 2;
        big.append(padding, 'x');
        big.append("\"}");
        ASSERT_EQ(big.size(), RoomLimits::kMaxServerMessageBytes);
        EXPECT_EQ(ServerErrorCodeOf(big), "<ok>");
        big.insert(big.size() - 2, "x");
        EXPECT_EQ(ServerErrorCodeOf(big), RoomErrors::kMessageTooLarge);
    }

    TEST(RoomProtocolTest, ParseServerMessageNeverAbortsOnAnyByte) {
        for (int byte = 0; byte < 256; ++byte) {
            const String one(1, static_cast<char>(byte));
            EXPECT_FALSE(ParseServerMessage(one).has_value()) << byte;
            const String inside = Format("{{\"v\":1,\"type\":\"error\",\"code\":\"{}\",\"message\":\"{}\"}}", one, one);
            const auto parsed = ParseServerMessage(inside);
            EXPECT_TRUE(parsed.has_value() || !parsed.error().code.empty()) << byte;
        }
        SUCCEED();
    }

    TEST(RoomProtocolTest, ParseServerMessageReadsWhatTheServerBuildsForAFullLobbyAndAGameSizedView) {
        LobbySnapshot lobby;
        lobby.room = "ABCDE";
        lobby.game = Repeat('g', RoomLimits::kMaxGameNameBytes);
        for (int seat = 0; seat < 8; ++seat) {
            lobby.seats.push_back(LobbySeat{seat, SeatKind::Human, Repeat('n', RoomLimits::kMaxNameBytes), true});
        }
        const auto parsedLobby = ParseServerMessage(MakeLobbyMessage(lobby));
        ASSERT_NE(ServerAs<LobbyMessage>(parsedLobby), nullptr);

        String view;
        JsonWriter viewWriter(view);
        viewWriter.BeginObject();
        viewWriter.Key("hand");
        viewWriter.BeginArray();
        for (int i = 0; i < 20000; ++i) {
            viewWriter.Value(i);
        }
        viewWriter.EndArray();
        viewWriter.EndObject();
        const String text = MakeViewMessage("ABCDE", 0, 5, false, view, "[]");
        ASSERT_GT(text.size(), RoomLimits::kMaxMessageBytes);
        ASSERT_LT(text.size(), RoomLimits::kMaxServerMessageBytes);
        const auto parsedView = ParseServerMessage(text);
        const auto* read = ServerAs<ViewMessage>(parsedView);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(read->view, view);
    }

    // ---- `rooms`: the answer to list_rooms ----------------------------------------------------------------------------------------

    namespace {

        RoomListing MakeListing(StringView code, int taken, int seats) {
            RoomListing listing;
            listing.room = code;
            listing.host = "Ann";
            listing.taken = taken;
            listing.seats = seats;
            return listing;
        }

        /// A `rooms` message of the game `g` with @p entries as the JSON text of its list and @p more as its `more` flag
        String RoomsWith(StringView entries, StringView more = "false") {
            return Message("rooms", Format(R"("game":"g","rooms":[{}],"more":{})", entries, more));
        }

        constexpr StringView kGoodEntry = R"({"room":"ABCDE","host":"Ann","taken":1,"seats":4,"started":false})";

    }  // namespace

    TEST(RoomProtocolTest, RoomsMessageRoundTripsAndOmitsEmptyOptions) {
        RoomListMessage list;
        list.game = "mahjong";
        list.rooms.push_back(MakeListing("ABCDE", 1, 4));
        RoomListing second = MakeListing("FGHJK", 4, 4);
        second.host = "Bob";
        second.started = true;
        second.options = R"({"hands":8,"hintsAllowed":true})";
        list.rooms.push_back(second);
        list.more = true;

        const String text = MakeRoomListMessage(list);
        const JsonDoc json(text);
        EXPECT_EQ(GetParamString(json.Root(), "type"), "rooms");
        EXPECT_EQ(GetParamInt(json.Root(), "v"), 1);
        const Optional<JsonView> listed = FindParam(json.Root(), "rooms");
        ASSERT_TRUE(listed && listed->IsArray());
        EXPECT_FALSE(FindParam(ItemAt(*listed, 0), "options").has_value());
        EXPECT_TRUE(FindParam(ItemAt(*listed, 1), "options").has_value());

        const auto parsed = ParseServerMessage(text);
        const auto* read = ServerAs<RoomListMessage>(parsed);
        ASSERT_NE(read, nullptr);
        EXPECT_EQ(GetServerMessageType(*parsed), "rooms");
        EXPECT_EQ(read->game, "mahjong");
        EXPECT_TRUE(read->more);
        ASSERT_EQ(read->rooms.size(), 2u);
        EXPECT_EQ(read->rooms[0].room, "ABCDE");
        EXPECT_EQ(read->rooms[0].host, "Ann");
        EXPECT_EQ(read->rooms[0].taken, 1);
        EXPECT_EQ(read->rooms[0].seats, 4);
        EXPECT_FALSE(read->rooms[0].started);
        EXPECT_TRUE(read->rooms[0].options.empty());
        EXPECT_TRUE(read->rooms[1].started);
        EXPECT_EQ(read->rooms[1].options, second.options);
        EXPECT_EQ(MakeRoomListMessage(*read), text);

        const auto none = ParseServerMessage(MakeRoomListMessage(RoomListMessage{}));
        const auto* empty = ServerAs<RoomListMessage>(none);
        ASSERT_NE(empty, nullptr);
        EXPECT_TRUE(empty->rooms.empty());
        EXPECT_FALSE(empty->more);
    }

    TEST(RoomProtocolTest, RoomsMessageReadsTheCapAndRefusesOneMore) {
        const auto entries = [](size_t count) {
            String text;
            for (size_t i = 0; i < count; ++i) {
                text.append(i == 0 ? "" : ",");
                text.append(kGoodEntry.data(), kGoodEntry.size());
            }
            return text;
        };
        const auto atTheCap = ParseServerMessage(RoomsWith(entries(RoomLimits::kMaxListedRooms)));
        ASSERT_NE(ServerAs<RoomListMessage>(atTheCap), nullptr);
        EXPECT_EQ(ServerAs<RoomListMessage>(atTheCap)->rooms.size(), RoomLimits::kMaxListedRooms);
        EXPECT_EQ(ServerErrorCodeOf(RoomsWith(entries(RoomLimits::kMaxListedRooms + 1))), "bad_message");
        // The full answer is far inside the size limit of a client's message, so a server never builds a text it could not send
        RoomListMessage full;
        full.game = Repeat('g', RoomLimits::kMaxGameNameBytes);
        for (size_t i = 0; i < RoomLimits::kMaxListedRooms; ++i) {
            RoomListing listing = MakeListing("ABCDE", 1, static_cast<int>(RoomLimits::kMaxLobbySeats));
            listing.host = Repeat('h', RoomLimits::kMaxNameBytes);
            listing.turnLimit = RoomLimits::kMaxTurnLimit;
            listing.options = "{";
            for (size_t option = 0; option < RoomLimits::kMaxLobbyOptions; ++option) {
                listing.options += Format(R"({}"option{}":1000000)", option == 0 ? "" : ",", option);
            }
            listing.options += "}";
            full.rooms.push_back(listing);
        }
        EXPECT_LT(MakeRoomListMessage(full).size(), RoomLimits::kMaxMessageBytes);
        EXPECT_NE(ServerAs<RoomListMessage>(ParseServerMessage(MakeRoomListMessage(full))), nullptr);
    }

    TEST(RoomProtocolTest, RoomsMessageRefusesWhatIsNotAWellFormedList) {
        const auto entryWith = [](StringView room, StringView host, StringView taken, StringView seats, StringView started, StringView extra = {}) {
            return Format(R"({{"room":{},"host":{},"taken":{},"seats":{},"started":{}{}}})", room, host, taken, seats, started, extra);
        };
        const auto bad = [&](const char* label, const String& entry) { EXPECT_EQ(ServerErrorCodeOf(RoomsWith(entry)), "bad_message") << label; };
        EXPECT_EQ(ServerErrorCodeOf(RoomsWith(entryWith("\"ABCDE\"", "\"Ann\"", "4", "4", "false"))), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(RoomsWith(entryWith("\"ABCDE\"", "\"Ann\"", "0", "1", "true"))), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(RoomsWith(entryWith("\"ABCDE\"", "\"Ann\"", "1", "64", "false"))), "<ok>");
        bad("lower case code", entryWith("\"abcde\"", "\"Ann\"", "1", "4", "false"));
        bad("short code", entryWith("\"ABCD\"", "\"Ann\"", "1", "4", "false"));
        bad("long code", entryWith("\"ABCDEF\"", "\"Ann\"", "1", "4", "false"));
        bad("code with a forbidden letter", entryWith("\"ABCDO\"", "\"Ann\"", "1", "4", "false"));
        bad("code a number", entryWith("12345", "\"Ann\"", "1", "4", "false"));
        bad("host a number", entryWith("\"ABCDE\"", "5", "1", "4", "false"));
        bad("taken over seats", entryWith("\"ABCDE\"", "\"Ann\"", "5", "4", "false"));
        bad("taken negative", entryWith("\"ABCDE\"", "\"Ann\"", "-1", "4", "false"));
        bad("taken a string", entryWith("\"ABCDE\"", "\"Ann\"", "\"1\"", "4", "false"));
        bad("taken fractional", entryWith("\"ABCDE\"", "\"Ann\"", "1.5", "4", "false"));
        bad("seats zero", entryWith("\"ABCDE\"", "\"Ann\"", "0", "0", "false"));
        bad("seats over the bound", entryWith("\"ABCDE\"", "\"Ann\"", "1", "65", "false"));
        bad("seats negative", entryWith("\"ABCDE\"", "\"Ann\"", "0", "-1", "false"));
        bad("started a number", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "1"));
        bad("started null", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "null"));
        bad("options an array", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "false", R"(,"options":[1])"));
        bad("options with a string", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "false", R"(,"options":{"a":"x"})"));
        bad("options with an array", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "false", R"(,"options":{"a":[1]})"));
        bad("options with a fraction", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "false", R"(,"options":{"a":1.5})"));
        bad("options with null", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "false", R"(,"options":{"a":null})"));
        bad("an entry that is a string", "\"ABCDE\"");
        bad("an entry that is an array", "[]");
        bad("a missing host", R"({"room":"ABCDE","taken":1,"seats":4,"started":false})");
        bad("a missing seats", R"({"room":"ABCDE","host":"Ann","taken":1,"started":false})");
        String tooManyOptions = R"(,"options":{)";
        for (size_t i = 0; i <= RoomLimits::kMaxLobbyOptions; ++i) {
            tooManyOptions.append(Format(R"({}"o{}":1)", i == 0 ? "" : ",", i));
        }
        tooManyOptions.append("}");
        bad("more options than the lobby may carry", entryWith("\"ABCDE\"", "\"Ann\"", "1", "4", "false", tooManyOptions));

        EXPECT_EQ(ServerErrorCodeOf(Message("rooms", R"("game":"g","rooms":[],"more":"no")")), "bad_message");
        EXPECT_EQ(ServerErrorCodeOf(Message("rooms", R"("game":"g","rooms":[])")), "bad_message");
        EXPECT_EQ(ServerErrorCodeOf(Message("rooms", R"("game":"g","more":false)")), "bad_message");
        EXPECT_EQ(ServerErrorCodeOf(Message("rooms", R"("game":"g","rooms":{},"more":false)")), "bad_message");
        EXPECT_EQ(ServerErrorCodeOf(Message("rooms", R"("game":5,"rooms":[],"more":false)")), "bad_message");
        EXPECT_EQ(ServerErrorCodeOf(Message("rooms", R"("rooms":[],"more":false)")), "bad_message");
    }

    TEST(RoomProtocolTest, RoomsMessageIgnoresUnknownMembersAndKeepsStringsAsTheyCame) {
        const String text = Message("rooms", R"("game":"g","more":false,"extra":{"a":[1]},"rooms":[{"room":"ABCDE","host":"A\u00e9 n","taken":1,"seats":4,"started":false,"since":5,"extra":null}])");
        const auto parsed = ParseServerMessage(text);
        const auto* read = ServerAs<RoomListMessage>(parsed);
        ASSERT_NE(read, nullptr);
        ASSERT_EQ(read->rooms.size(), 1u);
        EXPECT_EQ(read->rooms[0].host, "A\xC3\xA9 n");
        const String rooms = MakeRoomListMessage(RoomListMessage{});
        EXPECT_EQ(ServerErrorCodeOf(rooms, rooms.size() - 1), RoomErrors::kMessageTooLarge);
        String withNul = rooms;
        withNul.insert(withNul.size() - 1, 1, '\0');
        EXPECT_EQ(ServerErrorCodeOf(withNul), "bad_message");
    }

    TEST(RoomProtocolTest, TheTurnLimitOfALobbyAndOfAListingIsZeroWhenAbsent) {
        const std::chrono::milliseconds longest = RoomLimits::kMaxTurnLimit;
        for (const std::chrono::milliseconds limit : {std::chrono::milliseconds(0), std::chrono::milliseconds(30000), longest}) {
            LobbySnapshot lobby;
            lobby.room = "ABCDE";
            lobby.game = "fake";
            lobby.turnLimit = limit;
            const auto lobbyParsed = ParseServerMessage(MakeLobbyMessage(lobby));
            ASSERT_NE(ServerAs<LobbyMessage>(lobbyParsed), nullptr) << limit.count();
            EXPECT_EQ(ServerAs<LobbyMessage>(lobbyParsed)->turnLimit, limit);

            RoomListMessage list;
            list.game = "fake";
            list.rooms.push_back(MakeListing("ABCDE", 1, 4));
            list.rooms[0].turnLimit = limit;
            const auto listParsed = ParseServerMessage(MakeRoomListMessage(list));
            ASSERT_NE(ServerAs<RoomListMessage>(listParsed), nullptr) << limit.count();
            EXPECT_EQ(At(ServerAs<RoomListMessage>(listParsed)->rooms, 0).turnLimit, limit);
        }

        // A server may write the 0 it need not write
        const auto zero = ParseServerMessage(Message("lobby", R"("room":"ABCDE","game":"fake","phase":"lobby","host":0,"seats":[],"turnLimitMs":0)"));
        ASSERT_NE(ServerAs<LobbyMessage>(zero), nullptr);
        EXPECT_EQ(ServerAs<LobbyMessage>(zero)->turnLimit, std::chrono::milliseconds(0));
    }

    TEST(RoomProtocolTest, ATurnLimitOutOfRangeOrNoIntegerIsBadMessageInEveryMessageThatCarriesIt) {
        const std::chrono::milliseconds longest = RoomLimits::kMaxTurnLimit;
        const Vector<String> bad = {"-1", Format("{}", longest.count() + 1), "1.5", "1e30", "99999999999999999999", "\"100\"", "true", "null", "[]", "{}"};
        for (const String& value : bad) {
            EXPECT_EQ(ErrorCodeOfText(Message("create_room", Format(R"("game":"g","name":"Bob","turnLimitMs":{})", value))), RoomErrors::kBadMessage) << value.c_str();
            const String lobby = Message("lobby", Format(R"("room":"ABCDE","game":"fake","phase":"lobby","host":0,"seats":[],"turnLimitMs":{})", value));
            EXPECT_EQ(ServerErrorCodeOf(lobby), "bad_message") << value.c_str();
            const String listing = Format(R"({{"room":"ABCDE","host":"Ann","taken":1,"seats":4,"started":false,"turnLimitMs":{}}})", value);
            EXPECT_EQ(ServerErrorCodeOf(RoomsWith(listing)), "bad_message") << value.c_str();
        }
    }

    // ---- What the tape reads differently from the DOM ----------------------------------------------------------------------------

    TEST(RoomProtocolTest, OfTwoEqualKeysTheFirstCounts) {
        const auto parsed = ParseClientMessage(R"({"v":1,"type":"choose_seat","seat":2,"seat":3})");
        const auto* message = As<ChooseSeatMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->seat, 2);
    }

    TEST(RoomProtocolTest, AKeyWrittenWithAnEscapeIsTheKeyOfThatName) {
        EXPECT_EQ(ErrorCodeOfText(R"({"v":1,"\u0074ype":"ping"})"), "<ok>");
        EXPECT_EQ(ServerErrorCodeOf(R"({"v":1,"\u0074ype":"pong"})"), "<ok>");
    }

    TEST(RoomProtocolTest, AByteOrderMarkIsNotValidJson) {
        const String bom = "\xEF\xBB\xBF";
        const auto client = ParseClientMessage(bom + String(kPlainPing));
        ASSERT_FALSE(client.has_value());
        EXPECT_EQ(client.error().code, RoomErrors::kBadMessage);
        EXPECT_EQ(client.error().message, "the message is not valid JSON");
        EXPECT_EQ(ServerErrorCodeOf(bom + R"({"v":1,"type":"pong"})"), RoomErrors::kBadMessage);
    }

    TEST(RoomProtocolTest, APayloadCarriesANumberPastADoubleAsNull) {
        // `1e999` is valid JSON for the tape; the writer of a document has no text for an infinity
        const auto parsed = ParseClientMessage(Message("create_room", R"("game":"g","name":"Bob","options":{"x":1e999})"));
        const auto* message = As<CreateRoomMessage>(parsed);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->options, R"({"x":null})");
    }

    TEST(RoomProtocolTest, ANumberThatIsNoInt64IsRefusedByAnIntegerField) {
        // `1e999` is valid JSON now; every field that wants an integer still says so
        for (const char* seat : {"1e999", "1.0", "1e2", "99999999999999999999"}) {
            const auto parsed = ParseClientMessage(Message("choose_seat", Format(R"("seat":{})", seat)));
            ASSERT_FALSE(parsed.has_value()) << seat;
            EXPECT_EQ(parsed.error().code, RoomErrors::kBadMessage) << seat;
            EXPECT_EQ(parsed.error().message, "'seat' must be an integer") << seat;
        }
        EXPECT_EQ(ErrorCodeOfText(R"({"v":1e999,"type":"ping"})"), RoomErrors::kBadMessage);
        const auto negativeZero = ParseClientMessage(Message("choose_seat", R"("seat":-0)"));
        const auto* message = As<ChooseSeatMessage>(negativeZero);
        ASSERT_NE(message, nullptr);
        EXPECT_EQ(message->seat, 0);
    }

    TEST(RoomProtocolTest, OneTapeReadsALongRunOfDifferentMessagesLikeAFreshOne) {
        const String longName = Repeat('n', 30);
        const Vector<String> inputs = {
            String(kPlainPing),
            Message("create_room", R"("game":"g","name":"Ann","options":{"a":[1,2,{"b":null}]},"public":true)"),
            R"({"v":1,"type":"ping")",
            Message("join_room", R"("code":"abcde","name":"Bob")"),
            Message("join_room", R"("code":"abcde","name":"Bob","token":"x")"),
            Message("action", R"("version":4,"action":{"move":[1,2]})"),
            Message("action", R"("version":-1,"action":{})"),
            "[]",
            Message("create_room", Format(R"("game":"g","name":"{}")", longName)),
            Message("choose_seat", R"("seat":2)"),
            Message("list_rooms", R"("game":"g")"),
            R"({"v":2,"type":"ping"})",
            String(),
            Message("start"),
        };
        JsonTape tape;
        for (int round = 0; round < 3; ++round) {
            for (const String& input : inputs) {
                const auto shared = ParseClientMessage(tape, input);
                const auto fresh = ParseClientMessage(input);
                ASSERT_EQ(shared.has_value(), fresh.has_value()) << input.c_str();
                if (shared) {
                    EXPECT_EQ(SerializeClientMessage(*shared), SerializeClientMessage(*fresh)) << input.c_str();
                } else {
                    EXPECT_EQ(shared.error().code, fresh.error().code) << input.c_str();
                    EXPECT_EQ(shared.error().message, fresh.error().message) << input.c_str();
                }
            }
        }
        const Vector<String> serverInputs = {
            R"({"v":1,"type":"pong"})",
            MakeErrorMessage("bad_message", "no", "ping"),
            MakeLeftMessage("left"),
            R"({"v":1,"type":"left"})",
            R"({"v":1,"type":"view","room":"ABCDE","seat":0,"version":1,"finished":false,"view":{"x":[1]},"actions":[{"a":1}]})",
            R"({"v":1,"type":"new_thing","x":1})",
            "{",
        };
        for (int round = 0; round < 3; ++round) {
            for (const String& input : serverInputs) {
                const auto shared = ParseServerMessage(tape, input);
                const auto fresh = ParseServerMessage(input);
                ASSERT_EQ(shared.has_value(), fresh.has_value()) << input.c_str();
                if (shared) {
                    EXPECT_EQ(shared->index(), fresh->index()) << input.c_str();
                } else {
                    EXPECT_EQ(shared.error().message, fresh.error().message) << input.c_str();
                }
            }
        }
    }

}  // namespace BECore::Tests
