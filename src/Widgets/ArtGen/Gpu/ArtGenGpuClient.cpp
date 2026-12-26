#include "ArtGenGpuClient.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Utils/Sha256.h>
#include <Widgets/ArtGen/ArtGenFileText.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <random>

namespace BECore {

    namespace {

        constexpr StringView kOutputFolder = "artgen/out";
        constexpr StringView kRecordSuffix = ".artgen.json";
        constexpr StringView kModelSuffix = ".glb";
        /// The generator's own file of a cleaned model (`RAW_SUFFIX` of artgen_service.py): no variant
        constexpr StringView kRawModelSuffix = ".raw.glb";
        constexpr StringView kSoundSuffix = ".flac";
        constexpr StringView kPictureSuffixes[] = {".png", ".jpg", ".jpeg", ".webp"};

        constexpr StringView kNoOrders = "the server takes no art orders yet";
        constexpr int kKeyWords = 4;
        constexpr int kRecordIndent = 2;
        constexpr size_t kReadChunkBytes = 64 * 1024;

        constexpr int kStatusUnauthorized = 401;
        constexpr int kStatusForbidden = 403;
        constexpr int kStatusNotFound = 404;
        constexpr int kStatusTimeout = 408;
        constexpr int kStatusGone = 410;
        constexpr int kStatusTooMany = 429;

        bool IsSuccess(int status) {
            return status >= 200 && status < 300;
        }

        /// An answer that says nothing of the order: a redirect (never followed), a server in trouble or one that asks to wait
        bool IsTransient(int status) {
            return status < 200 || (status >= 300 && status < 400) || status >= 500 || status == kStatusTimeout || status == kStatusTooMany;
        }

        /// What the server said, else its status
        String Said(const ArtGenGpuReply& reply) {
            String detail = ReadArtGenGpuRefusal(reply.body);
            return detail.empty() ? Format("the server answered HTTP {}", reply.status) : detail;
        }

        String MakeKey() {
            std::random_device random;
            String key;
            for (int word = 0; word < kKeyWords; ++word) {
                key += Format("{:08x}", static_cast<uint32_t>(random()));
            }
            return key;
        }

        /// None for a file the editor has no use for
        Optional<StringView> KindOfFile(StringView name) {
            if (AsciiText::EndsWithIgnoreCase(name, kRawModelSuffix)) {
                return std::nullopt;
            }
            if (AsciiText::EndsWithIgnoreCase(name, kModelSuffix)) {
                return kKindModel;
            }
            if (AsciiText::EndsWithIgnoreCase(name, kSoundSuffix)) {
                return kKindAudio;
            }
            for (const StringView suffix : kPictureSuffixes) {
                if (AsciiText::EndsWithIgnoreCase(name, suffix)) {
                    return kKindImage;
                }
            }
            return std::nullopt;
        }

        Optional<int64_t> SeedOf(StringView provenance) {
            JsonTape tape;
            if (provenance.empty() || !tape.Parse(provenance)) {
                return std::nullopt;
            }
            const Optional<int64_t> seed = GetParamInt(JsonView(tape, 0), "seed");
            return seed && *seed >= 0 ? seed : std::nullopt;
        }

        ArtGenVariant VariantAt(const Path& folder, StringView name, int64_t seed) {
            ArtGenVariant variant;
            variant.seed = seed;
            variant.path = String((folder / name).View());
            variant.provenancePath = String((folder / Format("{}{}", PathStem(name), kRecordSuffix)).View());
            variant.kind = String(KindOfFile(name).value_or(kKindImage));
            return variant;
        }

        String HexOf(const Sha256Digest& digest) {
            String text;
            for (const uint8_t byte : digest) {
                text += Format("{:02x}", byte);
            }
            return text;
        }

        /// Whether the file at @p path is there with these bytes, read in pieces
        bool FileHolds(const Path& path, uint64_t size, StringView sha256) {
            const Optional<FileInfo> info = GetFileInfo(path.View());
            if (!info || info->size != size) {
                return false;
            }
            auto file = File::Open(path.View(), FileMode::Read);
            if (!file) {
                return false;
            }
            Sha256Hasher hasher;
            Vector<uint8_t> chunk(kReadChunkBytes);
            while (true) {
                const auto read = file->Read(chunk.data(), chunk.size());
                if (!read) {
                    return false;
                }
                if (*read == 0) {
                    return HexOf(hasher.Finish()) == sha256;
                }
                hasher.Update(Span<const uint8_t>(chunk.data(), *read));
            }
        }

        /// The `.artgen.json` as the service writes one
        String RecordText(StringView provenance) {
            JsonTape tape;
            static_cast<void>(tape.Parse(provenance));
            String text;
            JsonWriter writer(text, kRecordIndent);
            WriteJsonSorted(writer, JsonView(tape, 0));
            text += '\n';
            return text;
        }

        ArtGenGpuPhase PhaseOf(ArtGenGpuEnd end) {
            switch (end) {
                case ArtGenGpuEnd::Done:
                    return ArtGenGpuPhase::Done;
                case ArtGenGpuEnd::Canceled:
                    return ArtGenGpuPhase::Canceled;
                case ArtGenGpuEnd::Failed:
                case ArtGenGpuEnd::Open:
                    break;
            }
            return ArtGenGpuPhase::Failed;
        }

    }  // namespace

    Path ArtGenGpuOutputFolder(const Path& appRoot, StringView id) {
        return appRoot / kOutputFolder / Format("gpu-{}", id);
    }

    ArtGenGpuClient::ArtGenGpuClient(UniquePtr<IArtGenGpuTransport> transport, Path userDirectory) : _transport(std::move(transport)), _userDirectory(std::move(userDirectory)) {}

    void ArtGenGpuClient::SetLogin(Optional<ArtGenGpuLogin> login) {
        DropRequest();
        _login = std::move(login);
        _refusedToken = false;
        _statusChecked = false;
        _failures = 0;
        _nextRequest = {};
        _link = ArtGenGpuLink::Ok;
        _notice.clear();
        _machine = ArtGenGpuMachine::Unknown;
        _machineNote.clear();
        _presets.clear();
        ++_version;
    }

    void ArtGenGpuClient::SetProject(const Path& appRoot) {
        if (appRoot == _root) {
            return;
        }
        DropRequest();
        _root = appRoot;
        _orders = {};
        _fetch.clear();
        _statusChecked = false;
        _failures = 0;
        _nextRequest = {};
        _storeNotice.clear();
        if (!_root.Empty()) {
            if (auto load = LoadArtGenGpuOrders(_userDirectory, _root.View())) {
                _orders = std::move(load->orders);
                _storeNotice = std::move(load->notice);
            } else {
                LOG_WARNING("ArtGen GPU: {}", load.error());
                _storeNotice = std::move(load.error());
            }
        }
        ShowSaved();
    }

    std::expected<void, String> ArtGenGpuClient::Submit(ArtGenGpuAsk ask) {
        if (!_login) {
            return std::unexpected(String("sign in to the GPU machine first"));
        }
        if (_refusedToken) {
            return std::unexpected(String("the server refused the token: sign in again"));
        }
        if (_root.Empty()) {
            return std::unexpected(String("there is no project to order for"));
        }
        if (_orders.open) {
            return std::unexpected(String("an order of this project is on its way already"));
        }
        ArtGenGpuSavedOrder order;
        if (!ask.context.empty()) {
            JsonTape tape;
            if (!tape.Parse(ask.context) || !JsonView(tape, 0).IsObject()) {
                return std::unexpected(String("the context of an order is one JSON object"));
            }
            order.context = SortedTextOf(JsonView(tape, 0));
        }
        if (ask.order.empty()) {
            return std::unexpected(String("there is nothing to order"));
        }
        order.key = MakeKey();
        order.url = _login->url;
        order.app = std::move(ask.app);
        order.preset = std::move(ask.preset);
        order.count = ask.count;
        order.order = std::move(ask.order);
        _orders.open = std::move(order);
        _statusChecked = false;
        _failures = 0;
        _nextRequest = {};
        ShowSaved();
        Save();
        return {};
    }

    void ArtGenGpuClient::Cancel() {
        if (!_orders.open) {
            return;
        }
        ArtGenGpuSavedOrder& order = *_orders.open;
        if ((!order.sent && order.id.empty()) || _view.phase == ArtGenGpuPhase::Fetching) {
            Finish(ArtGenGpuEnd::Canceled, {});
            return;
        }
        // A second cancel while the first one cannot get through ends the order here, so it never blocks the next one
        if (!CanReach(order) || (order.cancelRequested && _link != ArtGenGpuLink::Ok)) {
            Finish(ArtGenGpuEnd::Canceled, "the server was not told of the cancel");
            return;
        }
        if (order.cancelRequested) {
            return;
        }
        order.cancelRequested = true;
        _view.cancelRequested = true;
        _failures = 0;
        _nextRequest = {};
        Save();
        ++_version;
    }

    void ArtGenGpuClient::Tick(ArtGenGpuClock::time_point now) {
        while (Optional<ArtGenGpuReply> reply = _transport->TakeReply()) {
            // The reply of a dropped request may still arrive
            if (_asked == ArtGenGpuAsked::Nothing || reply->tag != _tag) {
                continue;
            }
            const ArtGenGpuAsked asked = _asked;
            _asked = ArtGenGpuAsked::Nothing;
            OnReply(asked, *reply, now);
        }
        StartNext(now);
    }

    Optional<ArtGenGpuClock::time_point> ArtGenGpuClient::GetNextRequestTime() const {
        if (_asked != ArtGenGpuAsked::Nothing || !_orders.open || !CanReach(*_orders.open)) {
            return std::nullopt;
        }
        return _nextRequest;
    }

    bool ArtGenGpuClient::CanReach(const ArtGenGpuSavedOrder& order) const {
        return _login && !_refusedToken && _login->url == order.url;
    }

    void ArtGenGpuClient::ShowSaved() {
        _view = {};
        if (_orders.open) {
            const ArtGenGpuSavedOrder& order = *_orders.open;
            _view.phase = order.id.empty() ? ArtGenGpuPhase::Sending : ArtGenGpuPhase::Queued;
            _view.id = order.id;
            _view.context = order.context;
            _view.cancelRequested = order.cancelRequested;
        } else if (_orders.last) {
            const ArtGenGpuSavedOrder& order = *_orders.last;
            _view.phase = PhaseOf(order.end);
            _view.id = order.id;
            _view.context = order.context;
            _view.error = order.error;
            const Path folder = ArtGenGpuOutputFolder(_root, order.id);
            for (const ArtGenGpuSavedFile& file : order.files) {
                ArtGenVariant variant = VariantAt(folder, file.name, file.seed);
                // The person may have cleared the folder since
                if (GetFileInfo(variant.path)) {
                    _view.variants.push_back(std::move(variant));
                }
            }
        }
        ++_version;
    }

    void ArtGenGpuClient::Save() {
        if (_root.Empty()) {
            return;
        }
        if (const auto saved = SaveArtGenGpuOrders(_userDirectory, _root.View(), _orders); !saved) {
            LOG_WARNING("ArtGen GPU: the orders are not kept: {}", saved.error());
            _storeNotice = saved.error();
        }
    }

    void ArtGenGpuClient::DropRequest() {
        if (_asked != ArtGenGpuAsked::Nothing) {
            _transport->Cancel();
            _asked = ArtGenGpuAsked::Nothing;
        }
    }

    void ArtGenGpuClient::Send(ArtGenGpuAsked asked, ArtGenGpuMethod method, String path, String body) {
        ArtGenGpuRequest request;
        request.tag = ++_tag;
        request.method = method;
        request.content = asked == ArtGenGpuAsked::File ? ArtGenGpuContent::File : ArtGenGpuContent::Json;
        request.address = _login->url;
        request.token = _login->token;
        request.path = std::move(path);
        request.body = std::move(body);
        _asked = asked;
        _transport->Start(std::move(request));
    }

    void ArtGenGpuClient::StartNext(ArtGenGpuClock::time_point now) {
        if (_asked != ArtGenGpuAsked::Nothing || !_login || _refusedToken) {
            return;
        }
        if (_orders.open) {
            if (!CanReach(*_orders.open)) {
                // Only into an empty notice: this runs every frame, and a frame must not build the sentence anew
                if (_notice.empty()) {
                    _notice = Format("this order was made on {}: sign in there, or cancel it", _orders.open->url);
                    ++_version;
                }
            } else if (now >= _nextRequest) {
                StartOrderRequest(now);
                if (_asked != ArtGenGpuAsked::Nothing) {
                    return;
                }
            }
        }
        if (_statusWanted) {
            _statusWanted = false;
            Send(ArtGenGpuAsked::Status, ArtGenGpuMethod::Get, String(kArtGenGpuStatusPath));
        }
    }

    void ArtGenGpuClient::StartOrderRequest(ArtGenGpuClock::time_point now) {
        ArtGenGpuSavedOrder& order = *_orders.open;
        if (order.id.empty()) {
            if (!order.sent) {
                if (!_statusChecked) {
                    Send(ArtGenGpuAsked::Status, ArtGenGpuMethod::Get, String(kArtGenGpuStatusPath));
                    return;
                }
                // Written before the request leaves: a crash after it must not forget that the server may have the order
                order.sent = true;
                Save();
            }
            const ArtGenGpuNewOrder body{order.key, order.app, order.preset, order.count, order.order};
            Send(ArtGenGpuAsked::Post, ArtGenGpuMethod::Post, String(kArtGenGpuOrdersPath), WriteArtGenGpuNewOrder(body));
            return;
        }
        if (order.cancelRequested) {
            Send(ArtGenGpuAsked::Cancel, ArtGenGpuMethod::Post, ArtGenGpuCancelPath(order.id), String(kArtGenGpuCancelBody));
            return;
        }
        if (_view.phase != ArtGenGpuPhase::Fetching) {
            Send(ArtGenGpuAsked::Poll, ArtGenGpuMethod::Get, ArtGenGpuOrderPath(order.id));
            return;
        }
        // One file a call, so that hashing what is there already never holds a frame for the whole order
        const ArtGenGpuFile& file = _fetch[_fetchIndex];
        if (!FileHolds(ArtGenGpuOutputFolder(_root, order.id) / file.name, file.size, file.sha256)) {
            Send(ArtGenGpuAsked::File, ArtGenGpuMethod::Get, ArtGenGpuFilePath(order.id, file.n));
        } else if (const auto taken = Take(file); !taken) {
            Wait(taken.error(), now);
        } else {
            Advance(now);
        }
    }

    void ArtGenGpuClient::OnReply(ArtGenGpuAsked asked, ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (reply.failure != ArtGenGpuFailure::None) {
            // A file the transport could not take whole, over its limit say, is not asked for ever
            if (asked == ArtGenGpuAsked::File && reply.failure == ArtGenGpuFailure::Protocol) {
                BadFile(reply.text, now);
            } else {
                Retry(reply.text, now);
            }
            return;
        }
        if (reply.status == kStatusUnauthorized || reply.status == kStatusForbidden) {
            _refusedToken = true;
            _link = ArtGenGpuLink::SignIn;
            _notice = "the server refused the token: sign in again";
            ++_version;
            return;
        }
        switch (asked) {
            case ArtGenGpuAsked::Status:
                OnStatus(reply, now);
                break;
            case ArtGenGpuAsked::Post:
                OnPosted(reply, now);
                break;
            case ArtGenGpuAsked::Poll:
                OnPolled(reply, now);
                break;
            case ArtGenGpuAsked::Cancel:
                OnCanceled(reply, now);
                break;
            case ArtGenGpuAsked::File:
                OnFile(reply, now);
                break;
            case ArtGenGpuAsked::Nothing:
                break;
        }
    }

    void ArtGenGpuClient::OnStatus(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (reply.status == kStatusNotFound) {
            Reached();
            _link = ArtGenGpuLink::NoOrders;
            _notice = String(kNoOrders);
            if (_orders.open && _orders.open->id.empty() && CanReach(*_orders.open)) {
                Abandon(String(kNoOrders));
            }
            return;
        }
        if (!IsSuccess(reply.status)) {
            Retry(Said(reply), now);
            return;
        }
        auto status = ReadArtGenGpuStatus(reply.body);
        if (!status) {
            Retry(status.error(), now);
            return;
        }
        Reached();
        _machine = status->machine;
        _machineNote = std::move(status->note);
        _presets = std::move(status->presets);
        _statusChecked = true;
        _statusWanted = false;
    }

    void ArtGenGpuClient::OnPosted(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (reply.status == kStatusNotFound) {
            Reached();
            _link = ArtGenGpuLink::NoOrders;
            _notice = String(kNoOrders);
            Abandon(String(kNoOrders));
            return;
        }
        // 429 is a refusal of this order, not a request to wait
        if (reply.status != kStatusTooMany && IsTransient(reply.status)) {
            Retry(Said(reply), now);
            return;
        }
        if (!IsSuccess(reply.status)) {
            Reached();
            Abandon(Format("the server refused the order: {}", Said(reply)));
            return;
        }
        auto id = ReadArtGenGpuOrderId(reply.body);
        if (!id) {
            Retry(id.error(), now);
            return;
        }
        Reached();
        ArtGenGpuSavedOrder& order = *_orders.open;
        order.id = std::move(*id);
        order.order.clear();
        Save();
        _view.id = order.id;
        _view.phase = ArtGenGpuPhase::Queued;
        _nextRequest = now;
    }

    void ArtGenGpuClient::OnPolled(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (reply.status == kStatusNotFound || reply.status == kStatusGone) {
            Reached();
            Abandon("the server no longer keeps this order");
            return;
        }
        if (IsTransient(reply.status)) {
            Retry(Said(reply), now);
            return;
        }
        if (!IsSuccess(reply.status)) {
            Reached();
            Abandon(Said(reply));
            return;
        }
        auto answer = ReadArtGenGpuOrder(reply.body);
        if (!answer) {
            Retry(answer.error(), now);
            return;
        }
        const ArtGenGpuSavedOrder& order = *_orders.open;
        if (answer->id != order.id) {
            Retry("the server answered about another order", now);
            return;
        }
        Reached();
        _view.note = answer->note;
        const bool over = answer->state == ArtGenGpuOrderState::Done || answer->state == ArtGenGpuOrderState::Failed || answer->state == ArtGenGpuOrderState::Canceled;
        if (over && order.cancelRequested) {
            Finish(ArtGenGpuEnd::Canceled, {});
            return;
        }
        switch (answer->state) {
            case ArtGenGpuOrderState::Queued:
            case ArtGenGpuOrderState::Running:
                _view.phase = answer->state == ArtGenGpuOrderState::Running ? ArtGenGpuPhase::Running : ArtGenGpuPhase::Queued;
                _view.ahead = answer->ahead;
                _view.percent = answer->percent;
                _nextRequest = order.cancelRequested ? now : now + kArtGenGpuPollInterval;
                break;
            case ArtGenGpuOrderState::Done:
                _nextRequest = now;
                StartFetch(*answer);
                break;
            case ArtGenGpuOrderState::Failed:
                Finish(ArtGenGpuEnd::Failed, answer->note.empty() ? String("the machine could not make the order") : std::move(answer->note));
                break;
            case ArtGenGpuOrderState::Canceled:
                Finish(ArtGenGpuEnd::Canceled, {});
                break;
        }
    }

    void ArtGenGpuClient::OnCanceled(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        if (IsTransient(reply.status)) {
            Retry(Said(reply), now);
            return;
        }
        Reached();
        const bool taken = IsSuccess(reply.status) || reply.status == kStatusNotFound || reply.status == kStatusGone;
        Finish(ArtGenGpuEnd::Canceled, taken ? String() : Format("the server did not take the cancel: {}", Said(reply)));
    }

    void ArtGenGpuClient::OnFile(const ArtGenGpuReply& reply, ArtGenGpuClock::time_point now) {
        const ArtGenGpuFile& file = _fetch[_fetchIndex];
        if (reply.status != kStatusNotFound && reply.status != kStatusGone && IsTransient(reply.status)) {
            Retry(Said(reply), now);
            return;
        }
        if (!IsSuccess(reply.status)) {
            Skip(file, reply.status == kStatusNotFound || reply.status == kStatusGone ? String("the server no longer keeps it") : Said(reply));
            Advance(now);
            return;
        }
        const Span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(reply.body.data()), reply.body.size());
        if (bytes.size() != file.size || HexOf(Sha256(bytes)) != file.sha256) {
            BadFile("it is not the file the server described", now);
            return;
        }
        const Path folder = ArtGenGpuOutputFolder(_root, _orders.open->id);
        auto written = CreateDirectories(folder.View());
        if (written) {
            written = WriteFileAtomically((folder / file.name).View(), bytes);
        }
        if (written) {
            written = Take(file);
        }
        if (!written) {
            Wait(Format("{} cannot be written: {}", file.name, written.error()), now);
            return;
        }
        Reached();
        Advance(now);
    }

    void ArtGenGpuClient::Reached() {
        _link = ArtGenGpuLink::Ok;
        _notice.clear();
        _failures = 0;
        ++_version;
    }

    void ArtGenGpuClient::Wait(String notice, ArtGenGpuClock::time_point now) {
        std::chrono::seconds delay = kArtGenGpuFirstRetry;
        for (uint32_t i = 0; i < _failures && delay < kArtGenGpuMaxRetry; ++i) {
            delay *= 2;
        }
        ++_failures;
        _nextRequest = now + std::min(delay, kArtGenGpuMaxRetry);
        _notice = std::move(notice);
        ++_version;
    }

    void ArtGenGpuClient::Retry(StringView why, ArtGenGpuClock::time_point now) {
        _link = ArtGenGpuLink::Offline;
        Wait(_orders.open ? Format("{}; trying again", why) : String(why), now);
    }

    void ArtGenGpuClient::Finish(ArtGenGpuEnd end, String error) {
        DropRequest();
        ArtGenGpuSavedOrder order = std::move(*_orders.open);
        _orders.open.reset();
        order.end = end;
        order.error = std::move(error);
        order.order.clear();
        order.cancelRequested = false;
        order.files.clear();
        for (const ArtGenVariant& variant : _view.variants) {
            order.files.push_back({String(PathFilename(variant.path)), variant.seed});
        }
        _view.phase = PhaseOf(end);
        _view.error = order.error;
        _view.ahead.reset();
        _view.percent.reset();
        _view.cancelRequested = false;
        _orders.last = std::move(order);
        _fetch.clear();
        _failures = 0;
        // Nothing is tried again for an order that is over
        if (_link == ArtGenGpuLink::Offline) {
            _notice.clear();
        }
        Save();
        ++_version;
    }

    void ArtGenGpuClient::Abandon(String error) {
        Finish(_orders.open->cancelRequested ? ArtGenGpuEnd::Canceled : ArtGenGpuEnd::Failed, std::move(error));
    }

    void ArtGenGpuClient::StartFetch(ArtGenGpuOrder& answer) {
        // The pictures of a run that made models only show them
        const bool models = std::any_of(answer.files.begin(), answer.files.end(), [](const ArtGenGpuFile& file) { return KindOfFile(file.name) == kKindModel; });
        _fetch.clear();
        _fetchIndex = 0;
        _fileAttempts = 0;
        _skipReason.clear();
        _view.phase = ArtGenGpuPhase::Fetching;
        _view.ahead.reset();
        _view.percent.reset();
        _view.skippedFiles = answer.refusedFiles;
        for (ArtGenGpuFile& file : answer.files) {
            const Optional<StringView> kind = KindOfFile(file.name);
            if (AsciiText::EndsWithIgnoreCase(file.name, kRawModelSuffix) || (models && kind != kKindModel)) {
                continue;
            }
            if (!kind) {
                Skip(file, "it is no picture, sound or model");
            } else if (!SeedOf(file.provenance)) {
                Skip(file, "it has no provenance with a seed");
            } else {
                _fetch.push_back(std::move(file));
            }
        }
        if (_fetch.empty()) {
            Finish(ArtGenGpuEnd::Failed, _skipReason.empty() ? String("the order brought no file") : Format("the order brought no file the editor can use: {}", _skipReason));
        }
    }

    std::expected<void, String> ArtGenGpuClient::Take(const ArtGenGpuFile& file) {
        // StartFetch() took only files with a seed
        ArtGenVariant variant = VariantAt(ArtGenGpuOutputFolder(_root, _orders.open->id), file.name, *SeedOf(file.provenance));
        if (auto written = WriteFileAtomically(variant.provenancePath, StringView(RecordText(file.provenance))); !written) {
            return written;
        }
        _view.variants.push_back(std::move(variant));
        return {};
    }

    void ArtGenGpuClient::Advance(ArtGenGpuClock::time_point now) {
        _fileAttempts = 0;
        _failures = 0;
        _nextRequest = now;
        ++_version;
        if (++_fetchIndex < _fetch.size()) {
            return;
        }
        if (_view.variants.empty()) {
            Finish(ArtGenGpuEnd::Failed, Format("no file of the order could be taken: {}", _skipReason));
        } else {
            Finish(ArtGenGpuEnd::Done, {});
        }
    }

    void ArtGenGpuClient::Skip(const ArtGenGpuFile& file, StringView why) {
        LOG_WARNING("ArtGen GPU: the file '{}' of an order is not taken: {}", file.name, why);
        ++_view.skippedFiles;
        _skipReason = Format("{}: {}", file.name, why);
    }

    void ArtGenGpuClient::BadFile(StringView why, ArtGenGpuClock::time_point now) {
        const ArtGenGpuFile& file = _fetch[_fetchIndex];
        if (++_fileAttempts >= kArtGenGpuFileAttempts) {
            Skip(file, why);
            Advance(now);
            return;
        }
        Wait(Format("{} did not arrive whole; trying again", file.name), now);
    }

}  // namespace BECore
