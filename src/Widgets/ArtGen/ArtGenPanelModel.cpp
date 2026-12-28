#include "ArtGenPanelModel.h"

#include <BECore/Application/CommandLine.h>
#include <BECore/Control/ControlService.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/TextureLibrary.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Utils/EngineTools.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/ArtGenPanelModel.gen.hpp>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenAtlasAccept.h>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/ArtGen/ArtGenLaunch.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuTransport.h>
#include <Widgets/ArtGen/Model3D/ArtGenModelAccept.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorSettings.h>
#include <Widgets/Export/ExportLaunch.h>
#include <Widgets/SceneEditor/SceneSelectionEvents.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <chrono>

namespace BECore {

    namespace {

        constexpr double kBytesPerGigabyte = 1e9;
        constexpr double kBytesPerMegabyte = 1e6;
        constexpr StringView kNotInstalled = "not_installed";
        constexpr StringView kNotRunning = "not_running";
        constexpr StringView kInstallStep = "install";
        constexpr StringView kNotConnectedText = "The generation service is not connected";
        constexpr StringView kStartingText = "Starting the generation service...";
        constexpr StringView kRunProgressText = "Generating art";
        constexpr StringView kSetProgressText = "Generating an art set";
        constexpr StringView kGpuRunProgressText = "Generating art on My GPU machine";
        constexpr StringView kGpuSetProgressText = "Generating an art set on My GPU machine";
        constexpr StringView kStartControlTip = "Turn on the editor's control API and run the generation service for it; it stops when the editor closes";
        constexpr StringView kStartBridgeTip = "Run tools/artgen/artgen_bridge.py of the engine for this editor; it stops when the editor closes";

        double SteadySeconds() {
            return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        }

        bool LaunchEngineBridge(uint16_t port, String& error) {
            const FileSystem& files = CoreManager::GetFileSystem();
            WarnOfProjectTool(files, kArtGenBridgeScript);
            const auto script = FindArtGenBridge(files);
            if (!script) {
                error = Format("no {} under the content roots (a packaged build?)", kArtGenBridgeScript);
                return false;
            }
            // The bridge judges a model with the editor's own program; a path that cannot be told leaves models without checks
            const auto executable = ResolveExportExecutable(CoreManager::GetCommandLine().GetProgramPath());
            return LaunchArtGenBridge(*script, port, ArtGenBridgeLogPath(EditorUserDirectory()), error, executable ? StringView(*executable) : StringView());
        }

        void EnableEditorGpu(ArtGenSession& session) {
            const FileSystem& files = CoreManager::GetFileSystem();
            WarnOfProjectTool(files, kArtGenBridgeScript);
            session.SetLocalServiceAvailable(FindArtGenBridge(files).has_value());
            if (const Path user = EditorUserDirectory(); !user.Empty()) {
                WarnOfProjectTool(files, Format("{}/workflows", kArtGenEngineFolder));
                session.EnableGpu(MakeArtGenGpuTransport(), user, FindArtGenEngineFolder(files));
            }
        }

        StringView DoingOf(ArtGenSetupAction action) {
            switch (action) {
                case ArtGenSetupAction::Plan:
                    return "Looking at this machine...";
                case ArtGenSetupAction::Install:
                    return "Installing the generator...";
                case ArtGenSetupAction::Start:
                    return "Starting the generator (a minute the first time)...";
                default:
                    return "Stopping the generator...";
            }
        }

        /// What the line under Accept says of an accept of @p name of @p kind: why a picture would not be written, else what of the app it replaces,
        /// else nothing
        String ReplaceNoticeOf(StringView name, StringView kind) {
            const TextureLibrary& library = CoreManager::GetTextureLibrary();
            String gameFile = ArtGenGameFile(name, kind);
            if (kind == kKindImage) {
                auto picture = ArtGenPictureFile(library, name);
                if (!picture) {
                    return picture.error();
                }
                gameFile = std::move(*picture);
                // Find, not Intern: a half-typed name stays out of the pool
                if (const Optional<PoolString> id = PoolString::Find(name); id && library.GetSprite(*id) != nullptr) {
                    return Format("Accept replaces the sprite '{}'", name);
                }
            }
            const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
            const Path file = assetsDir / kArtGenAssetsFolder / PathFilename(StringView(gameFile));
            // A file of the name in other letters is not replaced: Accept refuses it and says so
            if (assetsDir.Empty() || !GetFileInfo(file) || FindFileOfOtherCase(file)) {
                return {};
            }
            return Format("Accept replaces {}", gameFile);
        }

        void SetText(String& field, StringView value) {
            field.assign(value.data(), value.size());
        }

    }  // namespace

    ArtGenPanelModel::ArtGenPanelModel() {
        InitPresetRows();
        InitRunRows();
        InitSoundRows();
    }

    ArtGenPanelModel::~ArtGenPanelModel() {
        // Nothing ticks the order until the next model: its request must not stay in flight
        if (_services.session == nullptr && ArtGenSession::IsInstanceCreated()) {
            ArtGenSession::GetInstance().SuspendGpu();
        }
        StopSound();
        DropThumbnails();
        DropSounds();
        _referencePanel.DropThumbnail();
        _setPanel.DropThumbnails();
    }

    void ArtGenPanelModel::SetServices(ArtGenPanelServices services) {
        _services = std::move(services);
        _stale = true;
    }

    ArtGenSession& ArtGenPanelModel::GetSession() const {
        return _services.session != nullptr ? *_services.session : ArtGenSession::GetInstance();
    }

    ControlServerStatus ArtGenPanelModel::ControlStatus() {
        if (_services.controlStatus) {
            return _services.controlStatus();
        }
        ControlService& control = _services.control != nullptr ? *_services.control : CoreManager::GetControlService();
        return control.GetServerStatus();
    }

    void ArtGenPanelModel::Initialize() {
        Subscribe<SceneSelectionChangedEvent, &ArtGenPanelModel::OnSelectionChanged>(this);
        Subscribe<ArtGenVariantDropEvent, &ArtGenPanelModel::OnVariantDropped>(this);
        ArtGenSession& session = GetSession();
        session.SetAppRoot(CoreManager::GetFileSystem().GetRootPath().View());
        session.SetAcceptor(&AcceptForControl);
        session.SetSoundAcceptor(&AcceptSoundForControl);
        session.SetModelAcceptor(&AcceptModelForControl);
        session.SetKeeper(&KeepForControl);
        session.SetInstalledCheck(&IsInstalledForControl);
        session.SetAtlasPacker(&PackAtlasForControl);
        session.SetFrameMeasurer(&MeasureFrameForControl);
        session.SetAcceptBatch(&BeginAcceptBatch, &EndAcceptBatch);
        // A session that was handed in (a test) reads no sign-in of this computer and reaches no server
        if (_services.session == nullptr) {
            EnableEditorGpu(session);
        }
        Subscribe<RenderEvents::NewFrameEvent, &ArtGenPanelModel::OnNewFrame>(this);
        ControlService& service = _services.control != nullptr ? *_services.control : CoreManager::GetControlService();
        session.RegisterControl(service);
        _runJobHandle = service.Jobs().RegisterKind(kArtGenRunJobKind, _runJobKind);
        _setupJobHandle = service.Jobs().RegisterKind(kArtGenSetupJobKind, _setupJobKind);
        _slots.Register();
        _progressSource = EditorProgressRegistry::GetInstance().Register([this] { return ReadProgress(); });
    }

    Optional<EditorProgress> ArtGenPanelModel::ReadProgress() {
        const ArtGenSession& session = GetSession();
        if (session.IsServiceConnected() && session.IsSetupBusy()) {
            const ArtGenSetup& setup = session.GetSetup();
            return EditorProgress{DoingOf(setup.action), setup.GetFraction()};
        }
        if (!session.IsRunInWork()) {
            return {};
        }
        const ArtGenRun& run = session.GetRun();
        const bool gpu = run.target == ArtGenTarget::Gpu;
        // With nobody to talk to nothing is worked on: a queued request waits for a service, an order for a sign-in, and a service that fell
        // silent reports no more
        if (gpu ? !session.IsProviderReady(kArtGenGpuProvider) : !session.IsServiceConnected()) {
            return {};
        }
        EditorProgress progress{run.setName.empty() ? (gpu ? kGpuRunProgressText : kRunProgressText) : (gpu ? kGpuSetProgressText : kSetProgressText), {}};
        if (run.state == ArtGenRunState::Running) {
            progress.fraction = run.GetFraction();
        }
        return progress;
    }

    void ArtGenPanelModel::RefreshReplaceNotice(const ArtGenVariant* variant) {
        ArtGenAcceptView& view = _view.accept;
        const StringView kind = variant != nullptr ? StringView(variant->kind) : StringView();
        const uint64_t version = GetSession().Version();
        const uint32_t revision = CoreManager::GetTextureLibrary().GetRevision();
        if (!_noticeStale && view.sprite == _noticeName && kind == StringView(_noticeKind) && version == _noticeVersion && revision == _noticeRevision) {
            return;
        }
        _noticeStale = false;
        _noticeName = view.sprite;
        _noticeKind = String(kind);
        _noticeVersion = version;
        _noticeRevision = revision;
        view.replacesText.clear();
        if (variant != nullptr && view.spriteValid) {
            view.replacesText = ReplaceNoticeOf(StringView(view.sprite), kind);
        }
        view.replaces = !view.replacesText.empty();
    }

    TypedRef ArtGenPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    void ArtGenPanelModel::OnSelectionChanged(const SceneSelectionChangedEvent& event) {
        // The pointers are valid for this event only: the session holds the node and checks it alive before use
        GetSession().SetSelectedNode(event.nodes.empty() ? IntrusivePtr<SceneNode>() : IntrusivePtr<SceneNode>(event.nodes.back()));
    }

    void ArtGenPanelModel::OnNewFrame(const RenderEvents::NewFrameEvent& /*event*/) {
        ArtGenSession& session = GetSession();
        const auto now = std::chrono::steady_clock::now();
        session.TickGpu(now);
        if (const auto next = session.GetNextGpuRequestTime()) {
            CoreManager::GetFrameDemand().WakeAt(*next);
        }
        session.RetryUnsavedSets(now);
        if (const auto next = session.GetNextManifestRetry()) {
            CoreManager::GetFrameDemand().WakeAt(*next);
        }
    }

    double ArtGenPanelModel::Now() {
        return _services.clock ? _services.clock() : SteadySeconds();
    }

    void ArtGenPanelModel::Update() {
        ArtGenSession& session = GetSession();
        TakePastedToken();
        ApplyPresetEdits();
        LoadFirstPreset();
        if (_presetStale || _presetVersion != session.Version() || _formRevision != _form.GetRevision()) {
            _presetStale = false;
            _presetVersion = session.Version();
            _formRevision = _form.GetRevision();
            RefreshPreset();
            // What the slot's section offers follows the form's provider
            _runStale = true;
        }
        _view.preset.saveAsValid = IsValidSpriteName(StringView(_view.preset.saveAsName));
        ApplyRefEdits();
        const bool sessionMoved = _runVersion != session.Version();
        _runVersion = session.Version();
        UpdateRun(sessionMoved);
        UpdateAccept();
        RefreshPlaying();
        ApplySoundEdits();
        if (_soundStale) {
            _soundStale = false;
            RefreshSoundView();
        }
        if (_view.run.hasSounds && !_view.run.isSetJob) {
            SyncSounds(session.GetRun());
        } else {
            DropSounds();
        }
        if (_view.run.hasModels && !_view.run.isSetJob) {
            _models.Sync(session.GetRun(), _selectedSeed);
        } else {
            _models.Drop();
        }
        UpdateSoundAccept();

        const ControlServerStatus control = ControlStatus();
        if (control.listening && _bridgeWaitsForControl) {
            _bridgeWaitsForControl = false;
            StartBridge(control.port);
        }
        const bool connected = session.IsServiceConnected();
        if (connected && _bridgeStartedAt >= 0.0) {
            _bridgeStartedAt = -1.0;
            _stale = true;
        }
        const bool starting = !connected && IsStarting();
        if (_serviceProvider != _form.GetProvider()) {
            _serviceProvider = _form.GetProvider();
            _stale = true;
        }
        KeepGpuStatusFresh();
        if (!_stale && _version == session.Version() && _control == control && _connected == connected && _starting == starting) {
            return;
        }
        _stale = false;
        _version = session.Version();
        _control = control;
        _connected = connected;
        _starting = starting;
        RefreshService(control, starting);
        RefreshSetup();
        RefreshGpu();
    }

    void ArtGenPanelModel::EndUpdate() {
        ApplyNotedClicks();
        if (!std::exchange(_setTabDrawn, false)) {
            ReleaseSetTab();
        }
    }

    void ArtGenPanelModel::OnOpenChanged(bool open) {
        if (!open) {
            ReleaseSetTab();
            // A closed panel signs nobody in later
            _paste = {};
        } else {
            _gpuAskedAt.reset();
        }
    }

    bool ArtGenPanelModel::IsStarting() {
        if (_bridgeStartedAt < 0.0) {
            return false;
        }
        return Now() - _bridgeStartedAt < kBridgeStartSeconds;
    }

    void ArtGenPanelModel::StartBridge(uint16_t port) {
        _bridgeError.clear();
        _stale = true;
        const bool launched = _services.launchBridge ? _services.launchBridge(port, _bridgeError) : LaunchEngineBridge(port, _bridgeError);
        if (launched) {
            _bridgeStartedAt = Now();
        }
    }

    void ArtGenPanelModel::RefreshService(const ControlServerStatus& control, bool starting) {
        ArtGenSession& session = GetSession();
        ArtGenServiceView& view = _view.service;
        const ArtGenServiceStatus& status = session.GetServiceStatus();
        view.controlListening = control.listening;
        view.controlFailed = !control.listening && _bridgeWaitsForControl;
        view.connected = _connected;
        const StringView name(_serviceProvider);
        const ArtGenProvider* provider = session.FindProvider(name);
        // A service that lists no providers describes one generator, whatever the preset names
        const bool ofDefault = status.providers.empty() || name == kArtGenDefaultProvider;
        view.localSetup = status.providers.empty() || (provider != nullptr ? provider->capabilities.localSetup : ofDefault);
        view.ready = (ofDefault || provider != nullptr) && session.IsProviderReady(name);
        view.startedHere = status.startedHere;
        view.setupBusy = session.IsSetupBusy();
        view.runBusy = session.IsBusy();
        SetText(view.startTip, control.listening ? kStartBridgeTip : kStartControlTip);
        const bool onGpu = RunsOnGpu();
        if (onGpu) {
            view.localSetup = false;
            view.startedHere = false;
            view.line = ArtGenServiceLine::Gpu;
        } else if (!control.listening) {
            view.line = ArtGenServiceLine::ControlOff;
        } else if (!_connected) {
            view.line = starting ? ArtGenServiceLine::Starting : ArtGenServiceLine::NotConnected;
        } else {
            view.line = view.ready ? ArtGenServiceLine::Ready : ArtGenServiceLine::NotReady;
        }
        view.canStart = view.line == ArtGenServiceLine::ControlOff || view.line == ArtGenServiceLine::NotConnected;
        switch (view.line) {
            case ArtGenServiceLine::Starting:
                SetText(view.statusText, kStartingText);
                view.statusStyle = PanelTextStyle::Disabled;
                break;
            case ArtGenServiceLine::Ready:
                view.statusText = ofDefault ? Format("Service ready ({})", status.generator) : Format("{} ready", provider->title);
                view.statusStyle = PanelTextStyle::Success;
                break;
            case ArtGenServiceLine::NotReady:
                if (ofDefault) {
                    view.statusText = Format("Generator {}", provider != nullptr ? provider->state : status.state);
                } else if (provider != nullptr) {
                    view.statusText = Format("{}: {}", provider->title, ArtGenStateWords(StringView(provider->state)));
                } else {
                    view.statusText = Format("The service does not describe the provider '{}'", name);
                }
                view.statusStyle = PanelTextStyle::Warning;
                break;
            default:
                SetText(view.statusText, kNotConnectedText);
                view.statusStyle = PanelTextStyle::Warning;
                break;
        }
        const bool didNotConnect = _bridgeStartedAt >= 0.0 && _bridgeError.empty();
        if (!didNotConnect) {
            view.byHandText = Format("Or by hand: python engine/{} --port {}", kArtGenBridgeScript, control.port);
        } else if (ArtGenBridgeLogPath(EditorUserDirectory()).Empty()) {
            view.byHandText = Format("It did not connect: run it by hand: python engine/{} --port {}", kArtGenBridgeScript, control.port);
        } else {
            view.byHandText = Format("It did not connect: see {} in the editor's user folder, or run it by hand: python engine/{} --port {}", kArtGenBridgeLog, kArtGenBridgeScript, control.port);
        }
        view.bridgeError = _bridgeError;
        view.hasBridgeError = !_bridgeError.empty();
        // The default provider without a row has the service's own reason; another one without a row has none
        const StringView reason = provider != nullptr ? StringView(provider->reason) : (ofDefault ? StringView(status.reason) : StringView());
        view.hasReason = !onGpu && _connected && !view.ready && !reason.empty();
        view.reason = view.hasReason ? String(reason) : String();
    }

    void ArtGenPanelModel::RefreshSetup() {
        ArtGenSession& session = GetSession();
        ArtGenSetupView& view = _view.setup;
        view = ArtGenSetupView{};
        view.canAct = !session.IsBusy();
        // With no service, or on "My GPU machine", there is nothing to set up, but an action in work keeps its progress and Cancel
        if (!session.IsSetupBusy() && (!_connected || RunsOnGpu())) {
            return;
        }
        const ArtGenSetup& setup = session.GetSetup();
        const StringView state(session.GetServiceStatus().state);
        view.busy = session.IsSetupBusy();
        if (view.busy) {
            SetText(view.doing, DoingOf(setup.action));
            view.current = setup.current;
            view.hasCurrent = !setup.current.empty();
            const Optional<float> fraction = setup.GetFraction();
            view.hasProgress = fraction.has_value();
            if (fraction) {
                view.progress = *fraction;
                view.progressText = Format("{:.0f} / {:.0f} MB", static_cast<double>(setup.done) / kBytesPerMegabyte, static_cast<double>(setup.total) / kBytesPerMegabyte);
            }
            view.log = setup.log;
            view.hasLog = !setup.log.empty();
            // With no service any action can be cancelled: that only ends it here
            view.cancelShown = setup.action == ArtGenSetupAction::Install || !_connected;
            view.cancelRequested = setup.cancelRequested && _connected;
            return;
        }
        view.failed = setup.state == ArtGenSetupState::Failed;
        if (view.failed) {
            view.error = setup.error;
        }
        view.hasDoneLog = setup.state == ArtGenSetupState::Done && setup.action != ArtGenSetupAction::Plan && !setup.log.empty();
        if (view.hasDoneLog) {
            view.doneLog = setup.log;
        }
        view.setupError = _setupError;
        view.hasSetupError = !_setupError.empty();
        const bool localSetup = _view.service.localSetup;
        view.planShown = localSetup && setup.action == ArtGenSetupAction::Plan && setup.state == ArtGenSetupState::Done && state == kNotInstalled;
        view.notInstalled = localSetup && !view.planShown && state == kNotInstalled;
        view.notRunning = localSetup && state == kNotRunning;
        view.blocked = (view.notInstalled || view.notRunning) && !view.canAct;
        if (!view.planShown) {
            return;
        }
        view.platformText = Format("This machine: {}. {}", setup.platform, setup.platformNote);
        view.rootText = Format("Into {}:", setup.root);
        view.plan.reserve(setup.plan.size());
        for (const ArtGenSetupStep& step : setup.plan) {
            ArtGenPlanRow& row = view.plan.emplace_back();
            row.what = step.what;
            row.state = step.state;
            if (step.size > 0) {
                row.size = Format("{:.2f} GB", static_cast<double>(step.size) / kBytesPerGigabyte);
            }
            if (!step.licence.empty()) {
                row.tooltip = Format("Licence: {}\n{}", step.licence, step.dest);
            }
            view.fromSource = view.fromSource || StringView(step.state) == kInstallStep;
        }
        view.downloadSize = Format("{:.1f} GB", static_cast<double>(setup.downloadBytes) / kBytesPerGigabyte);
        view.downloadTip = Format("Download {}. Hover a row for its licence and where it goes. The download resumes if it stops", view.downloadSize);
    }

    bool ArtGenPanelModel::RunCommand(StringView id, StringView argument) {
        const auto is = [id](PoolString command) { return id == command.ToStringView(); };
        if (is(EditorCommandIds::kArtGenService)) {
            RunService(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtGenSetup)) {
            RunSetup(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtGenPreset)) {
            RunPreset(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtGenSaveAsOpened)) {
            OpenSaveAs();
            return true;
        }
        if (is(EditorCommandIds::kArtGenReference)) {
            RunReference(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtGenRun)) {
            RunRun(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtGenAccept)) {
            RunAccept(argument);
            return true;
        }
        if (is(EditorCommandIds::kArtGenListen)) {
            RunListen();
            return true;
        }
        if (is(EditorCommandIds::kArtGenPasteToken)) {
            PasteGpuToken();
            return true;
        }
        if (is(EditorCommandIds::kArtGenSignOut)) {
            SignOutGpu();
            return true;
        }
        return false;
    }

    void ArtGenPanelModel::RunService(StringView argument) {
        if (argument == ArtGenPanelArgs::kDisconnect) {
            GetSession().RequestServiceStop();
            return;
        }
        if (argument != ArtGenPanelArgs::kStart) {
            return;
        }
        const ControlServerStatus control = ControlStatus();
        if (control.listening) {
            StartBridge(control.port);
            return;
        }
        // The service talks to the editor over the control API, so Start turns it on first and the next Update starts the bridge once it listens
        _bridgeWaitsForControl = true;
        _stale = true;
        if (_services.startControl) {
            _services.startControl();
        } else {
            ApplicationEvents::StartControlServerRequestEvent::Emit();
        }
    }

    void ArtGenPanelModel::RunSetup(StringView argument) {
        ArtGenSession& session = GetSession();
        _stale = true;
        const auto request = [&](ArtGenSetupAction action) {
            auto requested = session.RequestSetup(action);
            _setupError = requested ? String() : requested.error();
        };
        if (argument == ArtGenPanelArgs::kPlan) {
            request(ArtGenSetupAction::Plan);
        } else if (argument == ArtGenPanelArgs::kInstall) {
            request(ArtGenSetupAction::Install);
        } else if (argument == ArtGenPanelArgs::kStart) {
            request(ArtGenSetupAction::Start);
        } else if (argument == ArtGenPanelArgs::kStop) {
            request(ArtGenSetupAction::Stop);
        } else if (argument == ArtGenPanelArgs::kCancel) {
            session.CancelSetup();
        } else if (argument == ArtGenPanelArgs::kDismiss) {
            _setupError.clear();
            session.ClearSetup();
        }
    }

}  // namespace BECore
