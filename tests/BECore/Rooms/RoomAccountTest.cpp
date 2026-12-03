#include <BECore/Rooms/RoomTestTickets.h>
#include <BECore/Rooms/TestClient.h>
#include <Common/Require.h>
#include <Rooms/RoomTicket.h>

namespace BECore::Tests {

    // The accounts of a hub (.claude/rules/rooms-accounts.md, "Rules"). The ticket itself: RoomTicketTest; the messages: RoomProtocolTest

    namespace {

        constexpr int64_t kUnixNow = 1700000000;
        constexpr int64_t kTicketSeconds = 120;
        constexpr StringView kOtherSecret = "fedcba9876543210fedcba9876543210";
        constexpr StringView kNoSuchCode = "ZZZZZ";

        /// A hub that takes accounts, with a wall clock of the test's
        class AccountHub {
        public:
            explicit AccountHub(RoomHubSettings settings = HubHarness::MakeSettings()) : harness(settings) {
                harness.Hub().EnableAccounts(RoomTicketVerifier(String(kTestTicketSecret), [this] { return unixSeconds; }));
            }

            int64_t unixSeconds = kUnixNow;
            HubHarness harness;
        };

        [[nodiscard]] String Ticket(StringView account = kTestAccount) {
            return MakeTestTicket(account, kUnixNow + kTicketSeconds);
        }

        void CreateSigned(HubHarness& harness, ConnectionId id, StringView ticket, StringView game = "fake") {
            CreateRoomMessage message{String(game), String("Ann")};
            message.ticket = String(ticket);
            harness.Send(id, message);
        }

        void JoinSigned(HubHarness& harness, ConnectionId id, StringView code, StringView ticket) {
            JoinRoomMessage message;
            message.code = String(code);
            message.name = "Bob";
            message.ticket = String(ticket);
            harness.Send(id, message);
        }

        /// A new connection that creates a room with @p ticket (empty: a guest)
        ConnectionId Host(HubHarness& harness, StringView ticket = {}) {
            const ConnectionId id = harness.Connect();
            CreateSigned(harness, id, ticket);
            return id;
        }

        /// A new connection that joins @p code with @p ticket (empty: a guest)
        ConnectionId Guest(HubHarness& harness, StringView code, StringView ticket = {}) {
            const ConnectionId id = harness.Connect();
            JoinSigned(harness, id, code, ticket);
            return id;
        }

        [[nodiscard]] bool IsIn(HubHarness& harness, ConnectionId id) {
            return !harness.Client(id).roomCode.empty();
        }

        /// What the last `joined` of the connection says of its account
        [[nodiscard]] bool JoinedWithAccount(HubHarness& harness, ConnectionId id) {
            const ReceivedMessage* joined = harness.Client(id).Last(RoomMessageTypes::kJoined);
            EXPECT_NE(joined, nullptr) << harness.Client(id).LastErrorCode().c_str();
            return joined && joined->GetBool("account");
        }

        /// The seats that the last `lobby` of the connection marks as having an account
        [[nodiscard]] Vector<int> AccountSeats(HubHarness& harness, ConnectionId id) {
            Vector<int> seats;
            const ReceivedMessage* message = harness.Client(id).Last(RoomMessageTypes::kLobby);
            if (!message) {
                ADD_FAILURE() << "no lobby";
                return seats;
            }
            const auto parsed = ParseServerMessage(StringView(message->text));
            const auto* lobby = parsed ? std::get_if<LobbyMessage>(&*parsed) : nullptr;
            if (!lobby) {
                ADD_FAILURE() << message->text.c_str();
                return seats;
            }
            for (const LobbySeat& seat : lobby->seats) {
                if (seat.account) {
                    seats.push_back(seat.seat);
                }
            }
            return seats;
        }

        /// A ticket that no hub of these tests takes, and the code of its refusal
        struct RefusedTicket {
            const char* label;
            String ticket;
            StringView code;
        };

        [[nodiscard]] Vector<RefusedTicket> RefusedTickets() {
            String forged = Ticket();
            forged.back() = forged.back() == 'A' ? 'B' : 'A';
            return {
                {"forged", std::move(forged), RoomErrors::kBadTicket},
                {"another secret", MakeRoomTicket(kOtherSecret, RoomTicketClaims{String(kTestAccount), MakeTestNonce(), kUnixNow + kTicketSeconds}), RoomErrors::kBadTicket},
                {"no ticket at all", "not-a-ticket", RoomErrors::kBadTicket},
                {"expired", MakeTestTicket(kTestAccount, kUnixNow), RoomErrors::kTicketExpired},
            };
        }

    }  // namespace

    TEST(RoomAccountTest, ASignedCreateAndJoinMarkTheirSeatsAndAGuestStaysAGuest) {
        AccountHub hub;
        const ConnectionId host = Host(hub.harness, Ticket(kTestAccount));
        const String code = hub.harness.Client(host).roomCode;
        const ConnectionId guest = Guest(hub.harness, code);
        const ConnectionId signedGuest = Guest(hub.harness, code, Ticket(kOtherTestAccount));

        EXPECT_TRUE(JoinedWithAccount(hub.harness, host));
        EXPECT_FALSE(JoinedWithAccount(hub.harness, guest));
        EXPECT_TRUE(JoinedWithAccount(hub.harness, signedGuest));
        for (const ConnectionId id : {host, guest, signedGuest}) {
            EXPECT_EQ(AccountSeats(hub.harness, id), (Vector<int>{0, 2})) << id;
        }
    }

    TEST(RoomAccountTest, ARefusedTicketMakesNoRoomAndNoMemberAndIsNoFailedJoin) {
        RoomHubSettings settings = HubHarness::MakeSettings();
        settings.maxFailedJoinsInRow = 2;
        AccountHub hub(settings);
        const ConnectionId host = Host(hub.harness);
        const String code = hub.harness.Client(host).roomCode;
        const ConnectionId stranger = hub.harness.Connect("10.0.0.1");

        for (const RefusedTicket& refused : RefusedTickets()) {
            CreateSigned(hub.harness, stranger, refused.ticket);
            EXPECT_EQ(hub.harness.Client(stranger).LastErrorCode(), refused.code) << refused.label;
            EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 1u) << refused.label;
            JoinSigned(hub.harness, stranger, code, refused.ticket);
            EXPECT_EQ(hub.harness.Client(stranger).LastErrorCode(), refused.code) << refused.label;
            EXPECT_FALSE(IsIn(hub.harness, stranger)) << refused.label;
        }
        EXPECT_FALSE(hub.harness.Client(stranger).closed) << "more refusals than failed joins close a connection";
        EXPECT_EQ(hub.harness.Client(host).Count(RoomMessageTypes::kLobby), 1u) << "the lobby never changed";

        // The client may come back without one
        JoinSigned(hub.harness, stranger, code, {});
        EXPECT_FALSE(JoinedWithAccount(hub.harness, stranger));
    }

    TEST(RoomAccountTest, ARefusedTicketIsAnsweredAlikeForARoomThatIsThereAndOneThatIsNot) {
        AccountHub hub;
        const ConnectionId host = Host(hub.harness);
        const String code = hub.harness.Client(host).roomCode;
        ASSERT_FALSE(hub.harness.Hub().HasRoom(kNoSuchCode));

        for (const RefusedTicket& refused : RefusedTickets()) {
            const ConnectionId known = Guest(hub.harness, code, refused.ticket);
            const ConnectionId unknown = Guest(hub.harness, kNoSuchCode, refused.ticket);
            const String answer = Require(hub.harness.Client(known).Last(RoomMessageTypes::kError)).text;
            EXPECT_EQ(Require(hub.harness.Client(unknown).Last(RoomMessageTypes::kError)).text, answer) << refused.label;
        }

        // A good ticket with a wrong code is a guess like any other, and is not spent by it
        const String ticket = Ticket();
        const ConnectionId guesser = Guest(hub.harness, kNoSuchCode, ticket);
        EXPECT_EQ(hub.harness.Client(guesser).LastErrorCode(), RoomErrors::kUnknownRoom);
        JoinSigned(hub.harness, guesser, code, ticket);
        EXPECT_TRUE(JoinedWithAccount(hub.harness, guesser));
    }

    TEST(RoomAccountTest, ATicketAdmitsOneMemberOnce) {
        AccountHub hub;
        const String creating = Ticket(kTestAccount);
        const ConnectionId host = Host(hub.harness, creating);
        const ConnectionId other = Host(hub.harness);
        const String joining = Ticket(kOtherTestAccount);
        const ConnectionId guest = Guest(hub.harness, hub.harness.Client(host).roomCode, joining);
        ASSERT_TRUE(IsIn(hub.harness, guest));

        // Not in the room it was used for, not in another one, and not for a new room; leaving does not give it back
        hub.harness.Leave(guest);
        for (const String& spent : {creating, joining}) {
            for (const ConnectionId room : {host, other}) {
                const ConnectionId thief = Guest(hub.harness, hub.harness.Client(room).roomCode, spent);
                EXPECT_EQ(hub.harness.Client(thief).LastErrorCode(), RoomErrors::kTicketUsed);
                EXPECT_FALSE(IsIn(hub.harness, thief));
            }
            const ConnectionId thief = Host(hub.harness, spent);
            EXPECT_EQ(hub.harness.Client(thief).LastErrorCode(), RoomErrors::kTicketUsed);
        }
        EXPECT_EQ(hub.harness.Hub().GetRoomCount(), 2u);
    }

    TEST(RoomAccountTest, ARefusedCreateOrJoinSpendsNoTicket) {
        RoomHubSettings settings = HubHarness::MakeSettings();
        settings.maxRooms = 2;
        AccountHub hub(settings);
        HubHarness& harness = hub.harness;
        const ConnectionId host = Host(harness, Ticket(kTestAccount));
        const String code = harness.Client(host).roomCode;
        Vector<ConnectionId> guests;
        for (int i = 1; i < FakeSeatedGame::kSeatCount; ++i) {
            guests.push_back(Guest(harness, code));
        }

        const String ticket = Ticket(kOtherTestAccount);
        const ConnectionId late = harness.Connect();
        JoinSigned(harness, late, code, ticket);
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kRoomFull);
        // The room's other refusals come before the account's
        JoinSigned(harness, late, code, Ticket(kTestAccount));
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kRoomFull);

        harness.Leave(guests[0]);
        const String second = Ticket(kTestAccount);
        JoinSigned(harness, late, code, second);
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kAccountInRoom);
        harness.SendText(late, Format(R"({{"v":1,"type":"join_room","code":"{}","name":"","ticket":"{}"}})", code, ticket));
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kBadName);
        CreateSigned(harness, late, ticket, "no such game");
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kUnknownGame);
        CreateSigned(harness, host, ticket);
        EXPECT_EQ(harness.Client(host).LastErrorCode(), RoomErrors::kAlreadyInRoom);

        const ConnectionId filler = Host(harness);
        CreateSigned(harness, late, ticket);
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kTooManyRooms);
        harness.Start(filler);
        JoinSigned(harness, late, harness.Client(filler).roomCode, ticket);
        EXPECT_EQ(harness.Client(late).LastErrorCode(), RoomErrors::kGameStarted);

        // After all that both tickets are as good as new
        JoinSigned(harness, late, code, ticket);
        EXPECT_TRUE(JoinedWithAccount(harness, late));
        harness.Leave(filler);
        const ConnectionId elsewhere = Host(harness, second);
        EXPECT_TRUE(JoinedWithAccount(harness, elsewhere));
    }

    TEST(RoomAccountTest, AnAccountHasOneSeatOfARoomUntilItsMemberIsGone) {
        AccountHub hub;
        HubHarness& harness = hub.harness;
        const ConnectionId host = Host(harness);
        const String code = harness.Client(host).roomCode;
        const ConnectionId first = Guest(harness, code, Ticket());

        const ConnectionId second = Guest(harness, code, Ticket());
        EXPECT_EQ(harness.Client(second).LastErrorCode(), RoomErrors::kAccountInRoom);
        EXPECT_FALSE(IsIn(harness, second));
        EXPECT_EQ(AccountSeats(harness, host), (Vector<int>{1}));

        // The same account in another room is nobody's business
        const ConnectionId elsewhere = Host(harness, Ticket());
        EXPECT_TRUE(JoinedWithAccount(harness, elsewhere));

        harness.Leave(first);
        JoinSigned(harness, second, code, Ticket());
        EXPECT_TRUE(JoinedWithAccount(harness, second));
        // A dropped connection leaves a lobby too
        harness.Disconnect(second);
        EXPECT_TRUE(JoinedWithAccount(harness, Guest(harness, code, Ticket())));
    }

    TEST(RoomAccountTest, AReturnByTokenKeepsTheAccountAndReadsNoTicket) {
        AccountHub hub;
        HubHarness& harness = hub.harness;
        const ConnectionId host = Host(harness, Ticket(kTestAccount));
        const String code = harness.Client(host).roomCode;
        const ConnectionId signedGuest = Guest(harness, code, Ticket(kOtherTestAccount));
        const ConnectionId guest = Guest(harness, code);
        harness.Start(host);
        const String signedToken = harness.Client(signedGuest).token;
        const String guestToken = harness.Client(guest).token;
        harness.Disconnect(signedGuest);
        harness.Disconnect(guest);
        hub.unixSeconds += kTicketSeconds * 2;

        const ConnectionId back = harness.Connect();
        harness.JoinByToken(back, code, signedToken);
        EXPECT_TRUE(JoinedWithAccount(harness, back));
        // A ticket on the message changes nothing, whatever it is: a guest stays one
        const ConnectionId again = harness.Connect();
        harness.SendText(again, Format(R"({{"v":1,"type":"join_room","code":"{}","token":"{}","ticket":"{}"}})", code, guestToken, Ticket(kOtherTestAccount)));
        EXPECT_FALSE(JoinedWithAccount(harness, again));
        EXPECT_EQ(AccountSeats(harness, host), (Vector<int>{0, 1}));
    }

    TEST(RoomAccountTest, AHubWithoutAccountsMakesAGuestOfEveryTicket) {
        HubHarness harness;
        const String ticket = Ticket();
        const ConnectionId host = Host(harness, ticket);
        const String code = harness.Client(host).roomCode;
        const ConnectionId twin = Guest(harness, code, ticket);
        const ConnectionId nonsense = Guest(harness, code, "not a ticket");

        for (const ConnectionId id : {host, twin, nonsense}) {
            EXPECT_FALSE(JoinedWithAccount(harness, id)) << id;
        }
        EXPECT_EQ(AccountSeats(harness, host), Vector<int>{});
    }

    TEST(RoomAccountTest, NoTextTheHubSendsNamesAnAccountOrShowsATicket) {
        AccountHub hub;
        HubHarness& harness = hub.harness;
        Vector<String> tickets = {Ticket(kTestAccount), Ticket(kOtherTestAccount), Ticket(kTestAccount)};
        const ConnectionId host = Host(harness, tickets[0]);
        const String code = harness.Client(host).roomCode;
        const ConnectionId guest = Guest(harness, code, tickets[1]);
        Guest(harness, code, tickets[2]);  // account_in_room
        Guest(harness, code, tickets[1]);  // ticket_used
        for (RefusedTicket& refused : RefusedTickets()) {
            Guest(harness, code, refused.ticket);
            tickets.push_back(std::move(refused.ticket));
        }
        const ConnectionId browser = harness.Connect();
        harness.List(browser);
        harness.Start(host);
        const String token = harness.Client(guest).token;
        harness.Disconnect(guest);
        const ConnectionId back = harness.Connect();
        harness.JoinByToken(back, code, token);
        ASSERT_TRUE(PlayToTheEnd(harness, {host, back}));

        Vector<String> secrets = {String(kTestAccount), String(kOtherTestAccount)};
        secrets.insert(secrets.end(), tickets.begin(), tickets.end());
        for (const auto& [id, client] : harness.Clients()) {
            for (const String& secret : secrets) {
                EXPECT_EQ(CountTextsContaining(client, secret), 0u) << "connection " << id << " was sent " << secret.c_str();
            }
        }
    }

}  // namespace BECore::Tests
