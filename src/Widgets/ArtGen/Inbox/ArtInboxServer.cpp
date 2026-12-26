#include "ArtInboxServer.h"

#include <BECore/File/File.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuFiles.h>
#include <Widgets/ArtGen/Inbox/ArtInbox.h>

namespace BECore {

    namespace {

        constexpr StringView kNoOrders = "the server takes no art orders yet";
        constexpr StringView kTokenRefused = "the server refused the token: sign in again";
        constexpr StringView kGone = "the server no longer keeps it";

        constexpr int kStatusUnauthorized = 401;
        constexpr int kStatusForbidden = 403;
        constexpr int kStatusNotFound = 404;
        constexpr int kStatusTimeout = 408;
        constexpr int kStatusGone = 410;
        constexpr int kStatusTooMany = 429;

        bool IsSuccess(int status) {
            return status >= 200 && status < 300;
        }

        bool IsLost(int status) {
            return status == kStatusNotFound || status == kStatusGone;
        }

        /// An answer that says nothing of what was asked: a redirect (never followed), a server in trouble or one that asks to wait
        bool IsTransient(int status) {
            return status < 200 || (status >= 300 && status < 400) || status >= 500 || status == kStatusTimeout || status == kStatusTooMany;
        }

        /// What the server said, else its status
        String Said(const ArtGenGpuReply& reply) {
            String detail = ReadArtGenGpuRefusal(reply.body);
            return detail.empty() ? Format("the server answered HTTP {}", reply.status) : detail;
        }

    }  // namespace

    ArtInboxServer::ArtInboxServer(ArtInbox& inbox, UniquePtr<IArtGenGpuTransport> transport, Path userDirectory)
        : _inbox(inbox), _transport(std::move(transport)), _userDirectory(std::move(userDirectory)) {}

    void ArtInboxServer::Tick(ArtGenGpuClock::time_point now, StringView address, uint32_t signInStamp) {
        if (StringView(_root) != StringView(_inbox.GetRoot())) {
            _root = _inbox.GetRoot();
            Reset();
        }
        if (StringView(_address) != address || _signInStamp != signInStamp) {
            _signInStamp = signInStamp;
            FollowSignIn(address);
        }
        while (Optional<ArtGenGpuReply> reply = _transport->TakeReply()) {
            // The reply of a dropped request may still arrive
            if (_asked == ArtInboxAsked::Nothing || reply->tag != _tag) {
                continue;
            }
            const ArtInboxAsked asked = _asked;
            _asked = ArtInboxAsked::Nothing;
            OnReply(asked, *reply, now);
        }
        StartNext(now);
    }

    void ArtInboxServer::Refresh() {
        _listWanted = true;
        _nextRequest = {};
        _failures = 0;
        _problem.clear();
        ++_version;
    }

    bool ArtInboxServer::Get(StringView id) {
        const auto it = std::find_if(_remote.begin(), _remote.end(), [id](const ArtInboxRemoteOrder& order) { return StringView(order.id) == id; });
        if (it == _remote.end()) {
            return false;
        }
        it->asked = true;
        _nextRequest = {};
        _failures = 0;
        ++_version;
        return true;
    }

    Optional<ArtGenGpuClock::time_point> ArtInboxServer::GetNextRequestTime() const {
        if (_asked != ArtInboxAsked::Nothing || !_login || _refusedToken || _root.empty()) {
            return std::nullopt;
        }
        if (!_current.empty() || _listWanted || NextOrder() != nullptr) {
            return _nextRequest;
        }
        if (_panelOpen) {
            return std::max(_nextList, _nextRequest);
        }
        return std::nullopt;
    }

    void ArtInboxServer::FollowSignIn(StringView address) {
        Optional<FileInfo> info;
        if (!address.empty()) {
            info = GetFileInfo((_userDirectory / kArtGenGpuLoginFile).View());
        }
        const int64_t written = info ? info->modifyTimeNs : 0;
        const uint64_t size = info ? info->size : 0;
        if (StringView(_address) == address && _loginWritten == written && _loginSize == size) {
            return;
        }
        _address = String(address);
        _loginWritten = written;
        _loginSize = size;
        _login.reset();
        if (!address.empty()) {
            if (auto login = ReadArtGenGpuLogin(_userDirectory); !login) {
                LOG_WARNING("Art inbox: {}", login.error());
            } else if (*login && StringView((*login)->url) == address) {
                _login = std::move(*login);
            }
        }
        _refusedToken = false;
        Reset();
    }

    void ArtInboxServer::Reset() {
        DropRequest();
        _remote.clear();
        _current.clear();
        _files.clear();
        _listWanted = true;
        _nextList = {};
        _nextRequest = {};
        _failures = 0;
        _problem.clear();
        // A switch of the project is no new sign-in: a refused token stays refused
        _notice = _refusedToken ? String(kTokenRefused) : String();
        ++_version;
    }

    void ArtInboxServer::DropRequest() {
        if (_asked == ArtInboxAsked::Nothing) {
            return;
        }
        _transport->Cancel();
        if (_asked == ArtInboxAsked::Order) {
            _current.clear();
        }
        _asked = ArtInboxAsked::Nothing;
    }

    void ArtInboxServer::Send(ArtInboxAsked asked, ArtGenGpuContent content, String path) {
        ArtGenGpuRequest request;
        request.tag = ++_tag;
        request.method = ArtGenGpuMethod::Get;
        request.content = content;
        request.address = _login->url;
        request.token = _login->token;
        request.path = std::move(path);
        _asked = asked;
        _transport->Start(std::move(request));
    }

    const ArtInboxRemoteOrder* ArtInboxServer::NextOrder() const {
        const ArtInboxRemoteOrder* own = nullptr;
        for (const ArtInboxRemoteOrder& order : _remote) {
            // What the person asked for goes first
            if (order.asked) {
                return &order;
            }
            if (own == nullptr && order.ofThisApp) {
                own = &order;
            }
        }
        return own;
    }

    void ArtInboxServer::StartNext(ArtGenGpuClock::time_point now) {
        const Optional<ArtGenGpuClock::time_point> due = GetNextRequestTime();
        if (!due || now < *due) {
            return;
        }
        if (!_current.empty()) {
            StartFile(now);
        } else if (_listWanted || (_panelOpen && now >= _nextList)) {
            _listWanted = true;
            _nextList = now + kArtInboxListInterval;
            Send(ArtInboxAsked::List, ArtGenGpuContent::Json, String(kArtGenGpuOrdersPath));
        } else if (const ArtInboxRemoteOrder* next = NextOrder()) {
            _current = next->id;
            Send(ArtInboxAsked::Order, ArtGenGpuContent::Json, ArtGenGpuOrderPath(_current));
        }
    }

    void ArtInboxServer::StartFile(ArtGenGpuClock::time_point now) {
        const ArtGenGpuFile& file = _files[_fileIndex];
        if (ArtGenGpuFileHolds(ArtGenGpuOutputFolder(Path(StringView(_root)), _current) / file.name, file.size, file.sha256)) {
            Take(now);
        } else {
            Send(ArtInboxAsked::File, ArtGenGpuContent::File, ArtGenGpuFilePath(_current, file.n));
        }
    }

    void ArtInboxServer::OnReply(ArtInboxAsked asked, ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (reply.failure != ArtGenGpuFailure::None) {
            // A file the transport could not take whole, over its limit say, is not asked for ever
            if (asked == ArtInboxAsked::File && reply.failure == ArtGenGpuFailure::Protocol) {
                BadFile(reply.text, now);
            } else {
                Retry(asked, reply.text, now);
            }
            return;
        }
        if (reply.status == kStatusUnauthorized || reply.status == kStatusForbidden) {
            Refused();
            return;
        }
        switch (asked) {
            case ArtInboxAsked::List:
                OnList(reply, now);
                break;
            case ArtInboxAsked::Order:
                OnOrder(reply, now);
                break;
            case ArtInboxAsked::File:
                OnFile(reply, now);
                break;
            case ArtInboxAsked::Nothing:
                break;
        }
    }

    void ArtInboxServer::OnList(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (IsTransient(reply.status)) {
            Retry(ArtInboxAsked::List, Said(reply), now);
            return;
        }
        if (!IsSuccess(reply.status)) {
            Reached();
            _listWanted = false;
            _remote.clear();
            _notice = reply.status == kStatusNotFound ? String(kNoOrders) : Said(reply);
            ++_version;
            return;
        }
        const auto rows = ReadArtGenGpuOrders(reply.body);
        if (!rows) {
            Retry(ArtInboxAsked::List, rows.error(), now);
            return;
        }
        Reached();
        _listWanted = false;

        // The client takes the files of its open order itself
        const auto kept = LoadArtGenGpuOrders(_userDirectory, Path(StringView(_root)).View());
        const ArtGenGpuSavedOrder* open = kept && kept->orders.open ? &*kept->orders.open : nullptr;

        Vector<ArtInboxRemoteOrder> remote;
        for (const ArtGenGpuOrderRow& row : *rows) {
            if (row.state != ArtGenGpuOrderState::Done || _inbox.State().IsFetched(row.id) || (open != nullptr && (row.id == open->id || row.key == open->key))) {
                continue;
            }
            const auto known = std::find_if(_remote.begin(), _remote.end(), [&row](const ArtInboxRemoteOrder& order) { return order.id == row.id; });
            remote.push_back({row.id, row.app, !row.app.empty() && !_inbox.IsAnotherApp(row.app), known != _remote.end() && known->asked});
        }
        _remote = std::move(remote);
        ++_version;
    }

    void ArtInboxServer::OnOrder(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (IsTransient(reply.status)) {
            Retry(ArtInboxAsked::Order, Said(reply), now);
            return;
        }
        if (!IsSuccess(reply.status)) {
            Reached();
            _problem = Format("the order {} is not taken: {}", _current, IsLost(reply.status) ? String(kGone) : Said(reply));
            Close(_current);
            return;
        }
        auto answer = ReadArtGenGpuOrder(reply.body);
        if (!answer) {
            Retry(ArtInboxAsked::Order, answer.error(), now);
            return;
        }
        if (answer->id != _current) {
            Retry(ArtInboxAsked::Order, "the server answered about another order", now);
            return;
        }
        Reached();
        _nextRequest = now;
        if (answer->state != ArtGenGpuOrderState::Done) {
            _remote.erase(std::remove_if(_remote.begin(), _remote.end(), [this](const ArtInboxRemoteOrder& order) { return order.id == _current; }), _remote.end());
            _current.clear();
            ++_version;
            return;
        }
        _fileIndex = 0;
        _fileAttempts = 0;
        _skipped = answer->refusedFiles;
        _skipReason.clear();
        _files = SelectArtGenGpuFiles(*answer, [this](const ArtGenGpuFile& file, StringView why) {
            ++_skipped;
            _skipReason = Format("{}: {}", file.name, why);
        });
        if (_files.empty()) {
            _problem = Format("the order {} brought no file the editor can use{}{}", _current, _skipReason.empty() ? "" : ": ", _skipReason);
            Close(_current);
        }
    }

    void ArtInboxServer::OnFile(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (!IsLost(reply.status) && IsTransient(reply.status)) {
            Retry(ArtInboxAsked::File, Said(reply), now);
            return;
        }
        if (!IsSuccess(reply.status)) {
            Skip(IsLost(reply.status) ? String(kGone) : Said(reply));
            Advance(now);
            return;
        }
        const ArtGenGpuFile& file = _files[_fileIndex];
        const Span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(reply.body.data()), reply.body.size());
        if (!ArtGenGpuBytesMatch(file, bytes)) {
            BadFile("it is not the file the server described", now);
            return;
        }
        if (const auto written = WriteArtGenGpuBytes(ArtGenGpuOutputFolder(Path(StringView(_root)), _current), file, bytes); !written) {
            Wait(Format("{} cannot be written: {}", file.name, written.error()), now);
            return;
        }
        Reached();
        Take(now);
    }

    void ArtInboxServer::Reached() {
        _failures = 0;
        if (!_notice.empty()) {
            _notice.clear();
            ++_version;
        }
    }

    void ArtInboxServer::Wait(String notice, ArtGenGpuClock::time_point now) {
        std::chrono::seconds delay = kArtGenGpuFirstRetry;
        for (uint32_t i = 0; i < _failures && delay < kArtGenGpuMaxRetry; ++i) {
            delay *= 2;
        }
        ++_failures;
        _nextRequest = now + std::min(delay, kArtGenGpuMaxRetry);
        _notice = std::move(notice);
        ++_version;
    }

    void ArtInboxServer::Retry(ArtInboxAsked asked, StringView why, ArtGenGpuClock::time_point now) {
        if (asked == ArtInboxAsked::Order) {
            // One order the server cannot answer about must not hold back the others
            const auto it = std::find_if(_remote.begin(), _remote.end(), [this](const ArtInboxRemoteOrder& order) { return order.id == _current; });
            if (it != _remote.end()) {
                std::rotate(it, it + 1, _remote.end());
            }
            _current.clear();
        }
        Wait(Format("{}; trying again", why), now);
    }

    void ArtInboxServer::Refused() {
        _refusedToken = true;
        _remote.clear();
        _current.clear();
        _files.clear();
        _notice = String(kTokenRefused);
        ++_version;
    }

    void ArtInboxServer::Take(ArtGenGpuClock::time_point now) {
        const ArtGenGpuFile& file = _files[_fileIndex];
        if (const auto written = WriteArtGenGpuRecord(ArtGenGpuOutputFolder(Path(StringView(_root)), _current), file); !written) {
            Wait(Format("{} cannot be written: {}", file.name, written.error()), now);
            return;
        }
        Advance(now);
    }

    void ArtInboxServer::Advance(ArtGenGpuClock::time_point now) {
        _fileAttempts = 0;
        _failures = 0;
        _nextRequest = now;
        if (++_fileIndex < _files.size()) {
            return;
        }
        if (_skipped > 0) {
            _problem = Format("{} files of the order {} were not taken{}{}", _skipped, _current, _skipReason.empty() ? "" : ": ", _skipReason);
        }
        Close(_current);
        _inbox.Rescan();
    }

    void ArtInboxServer::Skip(StringView why) {
        const ArtGenGpuFile& file = _files[_fileIndex];
        LOG_WARNING("Art inbox: the file '{}' of the order {} is not taken: {}", file.name, _current, why);
        ++_skipped;
        _skipReason = Format("{}: {}", file.name, why);
        _notice.clear();
    }

    void ArtInboxServer::BadFile(StringView why, ArtGenGpuClock::time_point now) {
        if (++_fileAttempts >= kArtGenGpuFileAttempts) {
            Skip(why);
            Advance(now);
            return;
        }
        Wait(Format("{} did not arrive whole; trying again", _files[_fileIndex].name), now);
    }

    void ArtInboxServer::Close(StringView id) {
        if (const auto noted = _inbox.NoteFetched(id); !noted) {
            LOG_WARNING("Art inbox: the order {} is not noted as taken: {}", id, noted.error());
        }
        _remote.erase(std::remove_if(_remote.begin(), _remote.end(), [id](const ArtInboxRemoteOrder& order) { return StringView(order.id) == id; }), _remote.end());
        // Last: @p id may be _current itself
        _current.clear();
        _files.clear();
        ++_version;
    }

}  // namespace BECore
