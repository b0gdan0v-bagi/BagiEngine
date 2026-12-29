#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuClient.h>
#include <Widgets/ArtGen/Inbox/ArtInboxState.h>
#include <cstdint>

namespace BECore {

    class ArtInbox;

    /// The request in flight
    CORE_ENUM(ArtInboxAsked, uint8_t, Nothing, List, Order, File, Look, Choice)

    /// Between two looks at the server's list while the panel of the inbox is open
    inline constexpr std::chrono::seconds kArtInboxListInterval{30};

    /// An order the server has done whose files are not taken
    struct ArtInboxRemoteOrder {
        String id;
        /// The project it was ordered for, as the server names it; may be empty
        String app;
        bool ofThisApp = false;
        /// Its files were asked for (Get())
        bool asked = false;

        /// Whether its files are on the way or will be taken by themselves
        [[nodiscard]] bool IsTaken() const {
            return ofThisApp || asked;
        }
    };

    /**
     * @brief Takes into the project the done orders of the server of "My GPU machine" that are not there, whoever made them, and exchanges
     * the choices of those that are (the rules: Inbox/CLAUDE.md, "The server's orders"). Beside ArtGenGpuClient, with a transport of its own.
     * Main thread only; nothing moves without Tick()
     */
    class ArtInboxServer {
    public:
        /// @p userDirectory holds the sign-in and the client's orders
        ArtInboxServer(ArtInbox& inbox, UniquePtr<IArtGenGpuTransport> transport, Path userDirectory);

        ArtInboxServer(const ArtInboxServer&) = delete;
        ArtInboxServer& operator=(const ArtInboxServer&) = delete;

        /**
         * Takes the reply that came and starts the request that is due, for the project of the inbox
         * @param address the server signed in to; empty: signed out, and nothing is sent
         * @param signInStamp moves whenever the person may have signed in again: the sign-in file is looked at only then
         */
        void Tick(ArtGenGpuClock::time_point now, StringView address, uint32_t signInStamp);

        /// Asks for the list again at the next Tick(), also after a failure that is being waited out, and for the choices of every order the
        /// inbox holds, also of those the server turned away before
        void Refresh();

        /// Asks for the list at the next Tick(), without the choices Refresh() asks for
        void AskList();

        /// The `queued` and `running` orders of the last list; none before one
        [[nodiscard]] Optional<int32_t> GetOpenOrders() const {
            return _openOrders;
        }

        /// Takes the files of the order @p id of Remote(), whatever project it is of; false when there is no such one
        [[nodiscard]] bool Get(StringView id);

        /// While true the list is asked for again every kArtInboxListInterval; opening asks for it and for the choices
        void SetPanelOpen(bool open);

        /// Asks for the choices of the server orders the inbox order @p order holds files of
        void Look(StringView order);

        /// The inbox order picked in the panel, empty: none. Looked at when it changes and with each list while the panel is open
        void SetPicked(StringView order);

        /// Drops the request in flight, for an owner that stops ticking; a later Tick() asks again
        void Suspend() {
            DropRequest();
        }

        /// When Tick() next has a request to start; none while only a reply or a call can move it
        [[nodiscard]] Optional<ArtGenGpuClock::time_point> GetNextRequestTime() const;

        /// As the server listed them
        [[nodiscard]] const Vector<ArtInboxRemoteOrder>& Remote() const {
            return _remote;
        }

        /// A sentence about the link, else about the last order that did not come whole; empty: none
        [[nodiscard]] const String& GetNotice() const {
            return _notice.empty() ? _problem : _notice;
        }

        /// Moves with every change of Remote(), GetNotice() and GetOpenOrders()
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

    private:
        /// What the `POST` in flight makes the server hold of one inbox order, noted only once it is taken
        struct Sent {
            String order;
            Vector<ArtInboxWord> words;
        };

        void FollowSignIn(StringView address);
        /// Forgets what was learnt from the server and asks for the list anew
        void Reset();
        void DropRequest();
        void Send(ArtInboxAsked asked, ArtGenGpuContent content, String path, String body = {});
        [[nodiscard]] const ArtInboxRemoteOrder* NextOrder() const;

        void StartNext(ArtGenGpuClock::time_point now);
        /// One file a call, so that hashing what is there already never holds a frame for the whole order
        void StartFile(ArtGenGpuClock::time_point now);
        void OnReply(ArtInboxAsked asked, ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnList(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnOrder(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnFile(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);

        /// Whether a variant of the inbox is a file of the order @p id
        [[nodiscard]] bool Holds(StringView id) const;
        /// The order @p id of the server joins those whose choices are asked for
        void Queue(StringView id);
        /// Queue() for an order the last list named done; else the list is asked for once, the order may be done since
        void LookAt(StringView id);
        /// LookAt() every order that holds a word the server is not known to hold
        void LookAtPending();
        /// Queues, of the orders the list named done and the inbox holds, those that are due; @p before is what the list named last time
        void QueueListed(const Vector<String>& before);
        void OnLook(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnChoice(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        /// The choices of the order looked at are left alone until a refresh or a sign-in
        void TurnAway(StringView why, ArtGenGpuClock::time_point now);

        /// The server answered as it should
        void Reached();
        void Wait(String notice, ArtGenGpuClock::time_point now);
        /// The server was not reached or could not serve: what was asked is asked again later
        void Retry(ArtInboxAsked asked, StringView why, ArtGenGpuClock::time_point now);
        void Refused();
        /// Writes the record of the file that lies in the folder and goes to the next one
        void Take(ArtGenGpuClock::time_point now);
        void Advance(ArtGenGpuClock::time_point now);
        void Skip(StringView why);
        void BadFile(StringView why, ArtGenGpuClock::time_point now);
        /// The order @p id is not asked for again, with the files it brought or without them
        void Close(StringView id);

        ArtInbox& _inbox;
        UniquePtr<IArtGenGpuTransport> _transport;
        Path _userDirectory;
        /// The app root the rest was learnt for; empty: no project
        String _root;

        String _address;
        uint32_t _signInStamp = 0;
        /// The sign-in file as it was read, so that only a new one is read again
        int64_t _loginWritten = 0;
        uint64_t _loginSize = 0;
        Optional<ArtGenGpuLogin> _login;
        bool _refusedToken = false;

        Vector<ArtInboxRemoteOrder> _remote;
        Optional<int32_t> _openOrders;
        ArtInboxAsked _asked = ArtInboxAsked::Nothing;
        uint32_t _tag = 0;
        /// The epoch: due at the next Tick()
        ArtGenGpuClock::time_point _nextRequest{};
        ArtGenGpuClock::time_point _nextList{};
        ArtGenGpuBackoff _backoff;
        bool _listWanted = true;
        bool _panelOpen = false;

        /// The order whose answer is asked for or whose files are being taken
        String _current;
        Vector<ArtGenGpuFile> _files;
        size_t _fileIndex = 0;
        uint32_t _fileAttempts = 0;
        uint32_t _skipped = 0;
        String _skipReason;

        /// The ids the last list named done
        Vector<String> _done;
        /// The orders whose choices are due, in turn, the one of the request in flight (`_looked`) not among them
        Vector<String> _sync;
        String _looked;
        Vector<Sent> _sent;
        Vector<String> _turnedAway;
        /// Orders with a word to send that no list named done, for which the list was asked once
        Vector<String> _unlisted;
        String _picked;
        uint64_t _inboxVersion = 0;
        /// The next list that answers queues every order, so no word is looked for before it
        bool _everyWanted = true;
        /// Looks and downloads take turns: a `refresh` asked again and again fills `_sync` anew each time and must starve no order
        bool _lookedLast = false;

        String _notice;
        String _problem;
        uint32_t _version = 0;
    };

}  // namespace BECore
