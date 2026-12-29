#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuLogin.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuOrders.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuTransport.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuWire.h>
#include <chrono>
#include <cstdint>
#include <expected>
#include <utility>

namespace BECore {

    using ArtGenGpuClock = std::chrono::steady_clock;

    /// Between two looks at an order that waits or runs
    inline constexpr std::chrono::seconds kArtGenGpuPollInterval{3};
    /// The wait after a request that did not work, doubled with each further one up to kArtGenGpuMaxRetry
    inline constexpr std::chrono::seconds kArtGenGpuFirstRetry{5};
    inline constexpr std::chrono::seconds kArtGenGpuMaxRetry{60};
    /// Answers of a file that is not the one promised before it is left out
    inline constexpr uint32_t kArtGenGpuFileAttempts = 3;

    /// Where the order of the project stands: on its way to the server, in its queue, on the machine, coming back, or over
    CORE_ENUM(ArtGenGpuPhase, uint8_t, None, Sending, Queued, Running, Fetching, Done, Failed, Canceled)

    /// What stands between the editor and the server; Ok also while nothing was asked
    CORE_ENUM(ArtGenGpuLink, uint8_t, Ok, Offline, SignIn, NoOrders)

    /// The request in flight
    CORE_ENUM(ArtGenGpuAsked, uint8_t, Nothing, Status, Post, Poll, Cancel, File)

    /// What a caller orders
    struct ArtGenGpuAsk {
        String app;
        String preset;
        int32_t count = 1;
        /// WriteArtGenOrder()'s text
        String order;
        /// The compact text of one object of the caller's own, given back with the order, also after a restart; empty: none
        String context;
    };

    /// The order of the project as it stands: the one on its way, else the last one that ended
    struct ArtGenGpuOrderView {
        ArtGenGpuPhase phase = ArtGenGpuPhase::None;
        /// Empty until the server took the order
        String id;
        String context;
        /// Orders before this one in the queue
        Optional<int32_t> ahead;
        /// 0..100
        Optional<int32_t> percent;
        /// The server's note on the order
        String note;
        /// Why it failed, or what the person should know of how it ended
        String error;
        /// The files taken so far, in the order the server lists them
        Vector<ArtGenVariant> variants;
        /// Files of the order that were not taken
        uint32_t skippedFiles = 0;
        bool cancelRequested = false;
    };

    /// `<appRoot>/artgen/out/gpu-<id>`, where the files of an order go
    [[nodiscard]] Path ArtGenGpuOutputFolder(const Path& appRoot, StringView id);

    /**
     * @brief Drives one order of a project on "My GPU machine": sends it, follows it and takes its files (the rules:
     * `src/Widgets/ArtGen/Gpu/CLAUDE.md`, "The client"). Main thread only; nothing moves without Tick()
     */
    class ArtGenGpuClient {
    public:
        /// @p userDirectory keeps the orders
        ArtGenGpuClient(UniquePtr<IArtGenGpuTransport> transport, Path userDirectory);
        /// One last try of what the orders file has not taken
        ~ArtGenGpuClient();

        ArtGenGpuClient(const ArtGenGpuClient&) = delete;
        ArtGenGpuClient& operator=(const ArtGenGpuClient&) = delete;

        /// None: signed out, and nothing is sent. Also the way to try again after a refused token
        void SetLogin(Optional<ArtGenGpuLogin> login);

        /// The project whose order is driven; what the file holds of it resumes. Empty: no project. A file that cannot be read now is no project
        /// with no orders: Tick() reads it again. What was not saved of the project left is kept and saved later
        void SetProject(const Path& appRoot);

        /// Takes @p ask as the order of the project. Refused with a sentence when signed out, with no project, while one is on its way, while
        /// the orders file is not read and when the order cannot be kept in it
        [[nodiscard]] std::expected<void, String> Submit(ArtGenGpuAsk ask);

        /// Asks the server to cancel the order on its way. An order that never left, one whose files are coming and one whose server cannot
        /// be told end at once
        void Cancel();

        /// One look at the machine when the slot is free
        void RefreshStatus() {
            _statusWanted = true;
        }

        /// Drops the request in flight, for an owner that stops ticking; the next Tick() asks again
        void Suspend() {
            DropRequest();
        }

        /// Takes the reply that came, tries the orders file again when that is due and starts the request that is due
        /// @param mayRead false while the owner could not take an order found now: an orders file not read yet is left for later
        void Tick(ArtGenGpuClock::time_point now, bool mayRead = true);

        /// True once after a Tick() read the orders file that SetProject() could not: the order of the project is as after a restart
        [[nodiscard]] bool TakeRestored() {
            return std::exchange(_restored, false);
        }

        /// When Tick() next has something to start; none while only a reply or a call can move the client
        [[nodiscard]] Optional<ArtGenGpuClock::time_point> GetNextRequestTime() const;

        [[nodiscard]] const ArtGenGpuOrderView& GetOrder() const {
            return _view;
        }

        [[nodiscard]] ArtGenGpuLink GetLink() const {
            return _link;
        }

        /// A sentence about the link or the last trouble; empty: none
        [[nodiscard]] const String& GetNotice() const {
            return _notice;
        }

        /// A sentence about the orders file; empty: none
        [[nodiscard]] const String& GetStoreNotice() const {
            return _storeTrouble.empty() ? _storeNotice : _storeTrouble;
        }

        [[nodiscard]] ArtGenGpuMachine GetMachine() const {
            return _machine;
        }

        [[nodiscard]] const String& GetMachineNote() const {
            return _machineNote;
        }

        /// The presets the server names in its last status
        [[nodiscard]] const Vector<String>& GetPresets() const {
            return _presets;
        }

        /// Moves with every change of what the getters answer
        [[nodiscard]] uint32_t GetVersion() const {
            return _version;
        }

    private:
        /// Whether the server of @p order is the one signed in to and takes the token
        [[nodiscard]] bool CanReach(const ArtGenGpuSavedOrder& order) const;
        void ShowSaved();
        /// Reads the orders of `_root` into `_orders`; false: the file cannot be used now
        bool Read();
        /// Puts `_orders` into the file
        [[nodiscard]] std::expected<void, String> Write();
        /// Write() that keeps a failure as pending; false when the file has not taken the orders
        bool Save();
        void TickStore(ArtGenGpuClock::time_point now, bool mayRead);
        /// Whether the file is to be read or written again
        [[nodiscard]] bool IsStorePending() const {
            return _unread || _unsaved || !_unkept.empty();
        }
        /// The order is not sent before the file says it may have been
        [[nodiscard]] bool IsHeldByStore() const;
        void DropRequest();
        void Send(ArtGenGpuAsked asked, ArtGenGpuMethod method, String path, String body = {});

        void StartNext(ArtGenGpuClock::time_point now);
        void StartOrderRequest(ArtGenGpuClock::time_point now);
        void OnReply(ArtGenGpuAsked asked, ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnStatus(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnPosted(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnPolled(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnCanceled(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);
        void OnFile(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now);

        /// The server answered as it should
        void Reached();
        void Wait(String notice, ArtGenGpuClock::time_point now);
        /// The server was not reached or could not serve: the order is kept and tried again later
        void Retry(StringView why, ArtGenGpuClock::time_point now);
        void Finish(ArtGenGpuEnd end, String error);
        /// Finish() of a refusal or a loss, which is a cancel when one was asked for
        void Abandon(String error);

        void StartFetch(ArtGenGpuOrder& answer);
        /// Adds the file that lies in the folder to the variants, with its record beside it
        [[nodiscard]] std::expected<void, String> Take(const ArtGenGpuFile& file);
        void Advance(ArtGenGpuClock::time_point now);
        void Skip(const ArtGenGpuFile& file, StringView why);
        void BadFile(StringView why, ArtGenGpuClock::time_point now);

        UniquePtr<IArtGenGpuTransport> _transport;
        Path _userDirectory;
        Path _root;
        Optional<ArtGenGpuLogin> _login;
        /// What the file holds of this project
        ArtGenGpuProjectOrders _orders;
        ArtGenGpuOrderView _view;

        ArtGenGpuAsked _asked = ArtGenGpuAsked::Nothing;
        uint32_t _tag = 0;
        /// The epoch: due at the next Tick()
        ArtGenGpuClock::time_point _nextRequest{};
        uint32_t _failures = 0;
        /// The server answered `/status`, so an order that never left may be posted
        bool _statusChecked = false;
        bool _statusWanted = false;
        bool _refusedToken = false;

        /// The files of a done order that are to be taken, and the one in work
        Vector<ArtGenGpuFile> _fetch;
        size_t _fetchIndex = 0;
        uint32_t _fileAttempts = 0;
        /// Why the last file that was left out was
        String _skipReason;

        ArtGenGpuLink _link = ArtGenGpuLink::Ok;
        String _notice;
        String _storeNotice;
        /// Why the file is not read or not written now; empty while neither
        String _storeTrouble;
        /// The file of `_root` was not read, so `_orders` says nothing of it
        bool _unread = false;
        /// `_orders` holds what the file does not
        bool _unsaved = false;
        bool _restored = false;
        /// By root, the orders of projects left while they were not saved
        HashMap<String, ArtGenGpuProjectOrders> _unkept;
        /// The next try of the file; none until a Tick() has seen that one is wanted
        Optional<ArtGenGpuClock::time_point> _nextStoreTry;
        ArtGenGpuMachine _machine = ArtGenGpuMachine::Unknown;
        String _machineNote;
        Vector<String> _presets;
        uint32_t _version = 0;
    };

}  // namespace BECore
