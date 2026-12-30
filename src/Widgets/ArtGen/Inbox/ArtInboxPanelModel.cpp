#include "ArtInboxPanelModel.h"

#include <BECore/Audio/AudioManager.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Events/RenderEvents.h>
#include <Generated/ArtInboxPanelModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/ArtGen/ArtGenSound.h>
#include <Widgets/ArtGen/Inbox/ArtInboxControl.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/ArtGen/Inbox/ArtInboxWaveform.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/PanelAssets/ViewText.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr StringView kUseOnSelectedTip = "Put it on the node selected in the Scene Editor too";

        /// The line of a done accept: what was written
        String AcceptedText(const ArtGenAcceptAnswer& answer, StringView name) {
            if (answer.model) {
                return Format("Accepted as {}", *answer.model);
            }
            if (const Optional<String>& sound = answer.clip ? answer.clip : answer.wav) {
                return Format("Accepted as {}", *sound);
            }
            return answer.texturePath ? Format("Accepted as '{}' ({})", name, *answer.texturePath) : Format("Accepted as '{}'", name);
        }

    }  // namespace

    ArtInboxPanelModel::ArtInboxPanelModel() = default;

    ArtInboxPanelModel::~ArtInboxPanelModel() {
        // Nothing ticks the reader until the next model: its request must not stay in flight
        if (_services.session == nullptr && ArtGenSession::IsInstanceCreated()) {
            if (ArtInboxServer* server = ArtGenSession::GetInstance().GetArtInboxServer()) {
                server->Suspend();
            }
        }
        StopSound();
        DropTiles();
    }

    void ArtInboxPanelModel::SetServices(ArtInboxPanelServices services) {
        _services = std::move(services);
        _stale = true;
    }

    ArtGenSession& ArtInboxPanelModel::GetSession() const {
        return _services.session != nullptr ? *_services.session : ArtGenSession::GetInstance();
    }

    void ArtInboxPanelModel::Initialize() {
        ArtGenSession& session = GetSession();
        if (_services.transport) {
            session.EnableArtInboxServer(std::move(_services.transport), Path(_services.userDirectory));
        } else if (_services.session == nullptr) {
            // A session that was handed in reads no sign-in of this computer and reaches no server
            if (const Path user = EditorUserDirectory(); !user.Empty()) {
                session.EnableArtInboxServer(MakeArtGenGpuTransport(), user);
            }
        }
        Subscribe<RenderEvents::NewFrameEvent, &ArtInboxPanelModel::OnNewFrame>(this);
        _slots.Register();
    }

    TypedRef ArtInboxPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ArtInboxPanelModel::OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
        ArtGenSession& session = GetSession();
        session.TickArtInbox(std::chrono::steady_clock::now());
        if (const ArtInboxServer* server = session.GetArtInboxServer()) {
            if (const auto next = server->GetNextRequestTime()) {
                CoreManager::GetFrameDemand().WakeAt(*next);
            }
        }
    }

    void ArtInboxPanelModel::OnOpenChanged(bool open) {
        // The last call may come at shutdown, when asking for a gone session would make a new one
        if (_services.session == nullptr && !open && !ArtGenSession::IsInstanceCreated()) {
            return;
        }
        ArtGenSession& session = GetSession();
        if (ArtInboxServer* server = session.GetArtInboxServer()) {
            server->SetPanelOpen(open);
        }
        if (!open) {
            StopSound();
            // The next refresh, after a reopening, loads them again
            DropTiles();
            _stale = true;
        } else {
            // Files may have been put under artgen/out by hand, such as the archive of a CI run
            session.GetInbox().Rescan();
        }
    }

    void ArtInboxPanelModel::Update() {
        ArtGenSession& session = GetSession();
        const ArtInbox& inbox = session.GetInbox();
        const ArtInboxServer* server = session.GetArtInboxServer();
        const uint32_t serverVersion = server != nullptr ? server->GetVersion() : 0;
        if (_stale || _inboxVersion != inbox.Version() || _serverVersion != serverVersion) {
            _stale = false;
            _inboxVersion = inbox.Version();
            _serverVersion = serverVersion;
            Refresh();
        }
        UpdatePicked();
    }

    void ArtInboxPanelModel::UpdatePicked() {
        ArtInboxPickedView& view = _view.picked;
        if (_playing.IsValid() && !CoreManager::GetAudio().IsPlaying(_playing)) {
            _playing = AudioHandle{};
            _playingSeed.reset();
        }
        StringView model;
        view.isSound = false;
        view.canListen = false;
        for (ArtInboxTile& tile : _tiles) {
            if (!tile.measured && tile.clip && tile.clip->GetState() == ResourceState::Loaded) {
                tile.waveform = BuildArtGenWaveform(DecodedOfArtGenClip(*tile.clip), kArtGenWaveformBuckets);
                tile.seconds = tile.clip->GetDurationSeconds();
                tile.measured = true;
            }
            if (tile.seed != _seed) {
                continue;
            }
            if (tile.kind == kKindModel) {
                model = StringView(tile.path);
            }
            view.isSound = tile.kind == kKindAudio;
            view.canListen = view.isSound && tile.measured;
        }
        _modelView.Show(model);
        view.playing = _playingSeed.has_value();
        const SceneNode* node = GetSession().GetSelectedNodeIfAlive();
        const StringView refusal = node != nullptr ? HierarchyModel::UnsavedComponentRefusal(*node) : StringView();
        view.haveNode = node != nullptr && refusal.empty();
        if (!view.haveNode) {
            view.useOnSelected = false;
        }
        const StringView tip = refusal.empty() ? kUseOnSelectedTip : refusal;
        if (StringView(view.useOnSelectedTip) != tip) {
            view.useOnSelectedTip = String(tip);
        }
        view.canAccept = view.has && _seed && IsValidSpriteName(StringView(view.name));
        // Read on every call: the retry that writes the manifest moves neither the inbox nor the server
        const ArtGenSet* set = _pickedSet.empty() ? nullptr : GetSession().FindSet(StringView(_pickedSet));
        const StringView unsaved = set != nullptr ? StringView(set->unsaved) : StringView();
        if (StringView(_unsaved) != unsaved) {
            _unsaved = String(unsaved);
            view.unsaved = unsaved.empty() ? String() : Format("manifest.json is not written: {}; trying again", unsaved);
        }
    }

    void ArtInboxPanelModel::EndUpdate() {
        const Optional<int64_t> picked = std::exchange(_pickedSeed, std::nullopt);
        if (picked && picked != _seed) {
            StopSound();
            _seed = picked;
            SetMessage({}, false);
            _stale = true;
        }
    }

    void ArtInboxPanelModel::Refresh() {
        ArtGenSession& session = GetSession();
        ArtInbox& inbox = session.GetInbox();
        // The picked order is on screen, so a variant that came for it is seen
        if (const ArtInboxOrder* picked = inbox.Find(StringView(_selected)); picked != nullptr && !inbox.IsSeen(*picked)) {
            // Kept in memory when the file does not take it, which the notice says
            (void)inbox.MarkSeen(StringView(_selected));
        }

        _view.orders.clear();
        for (const ArtInboxOrder& order : inbox.Orders()) {
            ArtInboxOrderView& row = _view.orders.emplace_back();
            row.id = order.id;
            row.selected = order.id == _selected;
            row.newMark = inbox.IsSeen(order) ? "" : "new";
            row.subject = order.subject.empty() ? order.folder : order.subject;
            row.source = order.sourceTitle;
            row.date = MinuteOfTimestamp(StringView(order.date));
            row.kind = order.kind;
            row.count = order.variants.size();
            if (!order.madeFor.empty()) {
                row.madeFor = Format("made for {}", order.madeFor);
            }
        }
        _view.countText = Format("{} orders", _view.orders.size());

        _view.remote.clear();
        const ArtInboxServer* server = session.GetArtInboxServer();
        if (server != nullptr) {
            for (const ArtInboxRemoteOrder& order : server->Remote()) {
                ArtInboxRemoteView& row = _view.remote.emplace_back();
                row.id = order.id;
                if (!order.ofThisApp && !order.app.empty()) {
                    row.madeFor = Format("made for {}", order.app);
                }
                row.canGet = !order.IsTaken();
                row.state = order.IsTaken() ? "on the way" : "not taken";
            }
        }
        _view.empty = _view.orders.empty() && _view.remote.empty();
        _view.notice = inbox.GetNotice();
        if (_view.notice.empty() && server != nullptr) {
            _view.notice = server->GetNotice();
        }
        RefreshPicked();
    }

    void ArtInboxPanelModel::RefreshPicked() {
        ArtGenSession& session = GetSession();
        const ArtInbox& inbox = session.GetInbox();
        ArtInboxPickedView& view = _view.picked;
        const ArtInboxOrder* order = _selected.empty() ? nullptr : inbox.Find(StringView(_selected));
        view.has = order != nullptr;
        _pickedSet = order != nullptr ? order->set : String();
        view.canChoose = false;
        view.canReject = false;
        view.canUnmark = false;
        if (ArtInboxServer* server = session.GetArtInboxServer()) {
            server->SetPicked(order != nullptr ? StringView(_selected) : StringView());
        }
        if (order == nullptr) {
            _selected.clear();
            _seed.reset();
            view.title.clear();
            view.details.clear();
            view.madeFor.clear();
            StopSound();
            DropTiles();
            return;
        }
        SyncTiles(*order);
        view.title = order->subject.empty() ? order->folder : order->subject;
        view.details = Format("{}, preset {}, {}", order->sourceTitle, order->preset, MinuteOfTimestamp(StringView(order->date)));
        view.madeFor = order->madeFor.empty() ? String() : Format("made for {}", order->madeFor);
        const auto chosenTiles = std::count_if(_tiles.begin(), _tiles.end(), [](const ArtInboxTile& tile) { return tile.chosen; });
        for (const ArtInboxTile& tile : _tiles) {
            if (tile.seed == _seed) {
                // Of several chosen, which the server allows, Choose leaves one
                view.canChoose = !tile.chosen || chosenTiles > 1;
                view.canReject = !tile.rejected;
                view.canUnmark = tile.chosen || tile.rejected;
            }
        }
    }

    void ArtInboxPanelModel::SyncTiles(const ArtInboxOrder& order) {
        const ArtInbox& inbox = GetSession().GetInbox();
        bool same = _tiles.size() == order.variants.size();
        for (size_t i = 0; same && i < _tiles.size(); ++i) {
            const ArtInboxVariant& variant = order.variants[i];
            same = _tiles[i].path == variant.path && _tiles[i].fileSize == variant.fileSize && _tiles[i].fileTimeNs == variant.fileTimeNs;
        }
        if (!same) {
            StopSound();
            DropTiles();
            auto& resources = CoreManager::GetResourceManager();
            for (const ArtInboxVariant& variant : order.variants) {
                ArtInboxTile& tile = _tiles.emplace_back();
                tile.seed = variant.seed;
                tile.path = variant.path;
                tile.fileSize = variant.fileSize;
                tile.fileTimeNs = variant.fileTimeNs;
                tile.kind = variant.kind;
                if (variant.kind == kKindImage) {
                    tile.texture = resources.Load<ITexture>(StringView(variant.path));
                } else if (variant.kind == kKindAudio) {
                    tile.clip = resources.Load<AudioClip>(StringView(variant.path));
                }
            }
        }
        for (ArtInboxTile& tile : _tiles) {
            tile.chosen = inbox.IsChosen(order, tile.seed);
            tile.rejected = inbox.IsRejected(StringView(order.id), tile.seed);
        }
    }

    void ArtInboxPanelModel::DropTiles() {
        // Like the Generate panel's thumbnails and sounds: what was looked at must not stay in the cache until the editor closes
        for (const ArtInboxTile& tile : _tiles) {
            if (tile.texture || tile.clip) {
                CoreManager::GetResourceManager().Evict(StringView(tile.path));
            }
        }
        _tiles.clear();
        // Also forgets the file of the model, so one written again under the same path is read again
        _modelView.Show({});
    }

    void ArtInboxPanelModel::Select(StringView order) {
        ArtGenSession& session = GetSession();
        const ArtInbox& inbox = session.GetInbox();
        const ArtInboxOrder* found = inbox.Find(order);
        if (found == nullptr || StringView(_selected) == order) {
            return;
        }
        StopSound();
        _selected = String(order);
        _view.picked.name = SuggestedArtGenSpriteName(StringView(found->job), StringView(found->subject));
        _seed = inbox.ChosenOf(*found);
        for (const ArtInboxVariant& variant : found->variants) {
            if (!_seed && !inbox.IsRejected(order, variant.seed)) {
                _seed = variant.seed;
            }
        }
        if (!_seed && !found->variants.empty()) {
            _seed = found->variants.front().seed;
        }
        SetMessage({}, false);
        if (const auto marked = session.GetInbox().MarkSeen(order); !marked) {
            SetMessage(marked.error(), true);
        }
        _stale = true;
    }

    void ArtInboxPanelModel::Mark(Optional<int64_t> seed, ArtInboxChoice choice) {
        if (_selected.empty()) {
            return;
        }
        ArtGenSession& session = GetSession();
        const auto done = session.SetInboxChoice(StringView(_selected), seed, choice);
        SetMessage(done ? String() : done.error().message, !done);
        _stale = true;
    }

    void ArtInboxPanelModel::Listen() {
        if (_playingSeed) {
            StopSound();
            return;
        }
        for (const ArtInboxTile& tile : _tiles) {
            if (tile.seed == _seed && tile.clip && tile.clip->GetState() == ResourceState::Loaded) {
                // The Ui bus, as the Generate panel's previews: the game's Sfx level does not hide them
                _playing = CoreManager::GetAudio().Play(*tile.clip, AudioBus::Ui);
                _playingSeed = tile.seed;
            }
        }
    }

    void ArtInboxPanelModel::StopSound() {
        if (_playing.IsValid()) {
            CoreManager::GetAudio().Stop(_playing);
        }
        _playing = AudioHandle{};
        _playingSeed.reset();
    }

    void ArtInboxPanelModel::Accept() {
        if (_selected.empty() || !_seed || !IsValidSpriteName(StringView(_view.picked.name))) {
            return;
        }
        ArtInboxAcceptRequest request;
        request.name = _view.picked.name;
        request.useOnSelected = _view.picked.useOnSelected && GetSession().GetSelectedNodeIfAlive() != nullptr;
        const auto accepted = GetSession().AcceptInboxVariant(StringView(_selected), *_seed, request);
        SetMessage(accepted ? AcceptedText(*accepted, StringView(request.name)) : accepted.error().message, !accepted);
        _stale = true;
    }

    void ArtInboxPanelModel::SetMessage(String message, bool failed) {
        _view.picked.message = std::move(message);
        _view.picked.failed = failed;
    }

    bool ArtInboxPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kArtInboxSelect)) {
            Select(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtInboxRefresh)) {
            GetSession().GetInbox().Rescan();
            if (ArtInboxServer* server = GetSession().GetArtInboxServer()) {
                server->Refresh();
            }
            return true;
        }
        if (is(EditorCommandIds::kArtInboxGet)) {
            ArtInboxServer* server = GetSession().GetArtInboxServer();
            if (server != nullptr && server->Get(argument)) {
                _stale = true;
            }
            return true;
        }
        if (is(EditorCommandIds::kArtInboxChoose)) {
            if (_seed) {
                Mark(_seed, ArtInboxChoice::Chosen);
            }
            return true;
        }
        if (is(EditorCommandIds::kArtInboxReject)) {
            if (_seed) {
                Mark(_seed, ArtInboxChoice::Rejected);
            }
            return true;
        }
        if (is(EditorCommandIds::kArtInboxUnmark)) {
            if (_seed) {
                Mark(_seed, ArtInboxChoice::None);
            }
            return true;
        }
        if (is(EditorCommandIds::kArtInboxListen)) {
            Listen();
            return true;
        }
        if (is(EditorCommandIds::kArtInboxAccept)) {
            Accept();
            return true;
        }
        if (is(EditorCommandIds::kArtInboxRejectOrder)) {
            Mark(std::nullopt, ArtInboxChoice::Rejected);
            return true;
        }
        return false;
    }

}  // namespace BECore
