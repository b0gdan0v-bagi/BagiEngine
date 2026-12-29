#include "ArtGenSessionGpu.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuCatalog.h>
#include <Widgets/ArtGen/Gpu/ArtGenOrderWriter.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <Widgets/ArtGen/Sources/ArtGenSources.h>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        constexpr StringView kTitle = "My GPU machine";
        constexpr StringView kSignIn = "sign in to My GPU machine";
        constexpr StringView kSignInAgain = "the server refused the token: sign in again";
        constexpr StringView kNoOrdersReason = "the server takes no art orders yet";
        constexpr StringView kWaitsForSignIn = "sign in to My GPU machine to go on with the order, or cancel it";
        constexpr StringView kRecordSuffix = ".artgen.json";
        constexpr StringView kSketches = "artgen/sketches";

        bool IsOpen(ArtGenGpuPhase phase) {
            return phase == ArtGenGpuPhase::Sending || phase == ArtGenGpuPhase::Queued || phase == ArtGenGpuPhase::Running || phase == ArtGenGpuPhase::Fetching;
        }

        /// The capabilities of the comfyui presets the machine runs
        ArtGenProvider MakeRow() {
            ArtGenProvider row;
            row.name = String(kArtGenGpuProvider);
            row.title = String(kTitle);
            row.usesWorkflows = true;
            row.capabilities.kinds = {String(kKindImage), String(kKindAudio), String(kKindModel)};
            row.capabilities.negative = true;
            row.capabilities.referenceWeight = true;
            row.capabilities.seedReproduces = true;
            return row;
        }

        /// What a run keeps with its order, so that the order found after a restart is the same run again. @p more marks a job's run for further
        /// variants
        String ContextOf(const ArtGenRun& run, bool more) {
            String text;
            JsonWriter writer(text);
            writer.BeginObject();
            writer.Member("count", run.count);
            if (!run.setName.empty()) {
                writer.Member("job", StringView(run.jobName));
                writer.Member("more", more);
            }
            writer.Member("preset", StringView(run.preset));
            if (!run.presetData.empty()) {
                writer.Key("presetData");
                writer.Raw(StringView(run.presetData));
            }
            if (run.reference) {
                writer.Key("reference");
                WriteArtGenReference(writer, *run.reference);
            }
            if (run.seed) {
                writer.Member("seed", *run.seed);
            }
            if (!run.setName.empty()) {
                writer.Member("set", StringView(run.setName));
            }
            writer.Member("subject", StringView(run.subject));
            writer.EndObject();
            return text;
        }

        /// The run of a context; what it does not say stays as a new run has it
        ArtGenRun RunOfContext(StringView context, bool& more) {
            ArtGenRun run;
            run.target = ArtGenTarget::Gpu;
            more = false;
            JsonTape tape;
            if (context.empty() || !tape.Parse(context)) {
                return run;
            }
            const JsonView view(tape, 0);
            run.preset = StringOr(view, "preset");
            if (const Optional<JsonView> data = FindParam(view, "presetData"); data && data->IsObject()) {
                run.presetData = SortedTextOf(*data);
            }
            run.subject = StringOr(view, "subject");
            run.count = static_cast<int32_t>(std::clamp<int64_t>(GetParamInt(view, "count").value_or(1), 1, ArtGenSession::kMaxCount));
            run.seed = GetParamInt(view, "seed");
            if (IsGiven(view, "reference")) {
                if (auto reference = ReadArtGenReference(*FindParam(view, "reference"))) {
                    run.reference = std::move(*reference);
                }
            }
            run.setName = StringOr(view, "set");
            run.jobName = StringOr(view, "job");
            more = GetParamBool(view, "more").value_or(false);
            return run;
        }

        /// Copies a file of an order and its record into the folder of a set's job, under the names the service gives them
        std::expected<ArtGenVariant, String> CopyIntoJob(const ArtGenVariant& variant, const Path& appRoot, StringView set, StringView job) {
            const Path folder = SetFolder(appRoot, set) / job;
            if (auto made = CreateDirectories(folder.View()); !made) {
                return std::unexpected(made.error());
            }
            const String stem = Format("{}_{}", job, variant.seed);
            ArtGenVariant copy = variant;
            copy.path = String((folder / Format("{}{}", stem, PathExtension(variant.path))).View());
            copy.provenancePath = String((folder / Format("{}{}", stem, kRecordSuffix)).View());
            if (auto copied = CopyFileTo(variant.path, copy.path, CopyMode::Overwrite); !copied) {
                return std::unexpected(copied.error());
            }
            if (auto copied = CopyFileTo(variant.provenancePath, copy.provenancePath, CopyMode::Overwrite); !copied) {
                return std::unexpected(copied.error());
            }
            return copy;
        }

    }  // namespace

    ArtGenGpuRun::ArtGenGpuRun(UniquePtr<IArtGenGpuTransport> transport, const Path& user, Path engine)
        : client(std::move(transport), user), userDirectory(user), engineFolder(std::move(engine)), row(MakeRow()) {}

    std::expected<void, String> ArtGenGpuRun::SignIn(StringView address, const TodoSecret& token) {
        auto checked = CheckArtGenGpuAddress(address);
        if (!checked) {
            return std::unexpected(checked.error());
        }
        ArtGenGpuLogin login;
        login.url = std::move(*checked);
        login.token = token;
        if (auto old = ReadArtGenGpuLogin(userDirectory); old && *old) {
            login.extra = std::move((*old)->extra);
        }
        if (auto written = WriteArtGenGpuLogin(userDirectory, login); !written) {
            return std::unexpected(written.error());
        }
        url = login.url;
        loginNotice.clear();
        client.SetLogin(std::move(login));
        return {};
    }

    std::expected<void, String> ArtGenGpuRun::SignOut() {
        if (auto removed = DeleteArtGenGpuLogin(userDirectory); !removed) {
            return std::unexpected(removed.error());
        }
        url.clear();
        loginNotice.clear();
        client.SetLogin({});
        return {};
    }

    std::expected<void, String> ArtGenGpuRun::Submit(StringView appRoot, const ArtGenRun& run, bool more) {
        if (url.empty()) {
            return std::unexpected(String(kSignIn));
        }
        ArtGenOrderRequest request;
        request.appRoot = Path(appRoot);
        request.engineRoot = engineFolder;
        request.app = ArtGenOrderAppName(request.appRoot);
        request.preset = run.preset;
        request.draft = run.presetData;
        ArtGenOrderItem item;
        item.text = run.subject;
        // A named object is how an order carries the sketch of a job
        if (!run.setName.empty() && GetFileInfo((request.appRoot / kSketches / Format("{}.png", run.jobName)).View())) {
            item.name = run.jobName;
        }
        request.items.push_back(std::move(item));
        request.seed = run.seed;
        request.reference = run.reference;
        request.pictureCache = &pictures;
        auto order = WriteArtGenOrder(request);
        if (!order) {
            return std::unexpected(order.error());
        }
        ArtGenGpuAsk ask;
        ask.app = request.app;
        ask.preset = run.presetData.empty() ? run.preset : ArtGenOrderPresetName(StringView(run.preset));
        ask.count = run.count;
        ask.order = std::move(*order);
        ask.context = ContextOf(run, more);
        if (auto submitted = client.Submit(std::move(ask)); !submitted) {
            return std::unexpected(submitted.error());
        }
        _taken = 0;
        _copyError.clear();
        return {};
    }

    void ArtGenGpuRun::RefreshRow() {
        const ArtGenGpuLink link = client.GetLink();
        if (url.empty()) {
            row.state = String(kArtGenGpuSignedOut);
            row.reason = loginNotice.empty() ? String(kSignIn) : loginNotice;
        } else if (link == ArtGenGpuLink::SignIn) {
            row.state = String(kArtGenGpuSignedOut);
            row.reason = String(kSignInAgain);
        } else if (link == ArtGenGpuLink::NoOrders) {
            row.state = String(kArtGenGpuNoOrders);
            row.reason = String(kNoOrdersReason);
        } else {
            row.state = String(kGeneratorReady);
            row.reason = client.GetMachine() == ArtGenGpuMachine::Offline ? String(kArtGenGpuMachineOff) : String();
        }
    }

    bool ArtGenGpuRun::Poll() {
        const uint32_t version = client.GetVersion();
        if (_seenVersion == version) {
            return false;
        }
        _seenVersion = version;
        RefreshRow();
        return true;
    }

    bool ArtGenGpuRun::Follow(ArtGenRun& run, const Path& appRoot, FunctionRef<void(ArtGenVariant)> add) {
        const ArtGenGpuOrderView& order = client.GetOrder();
        run.ahead = order.ahead;
        run.percent = order.percent;
        run.cancelRequested = order.cancelRequested;
        if (url.empty()) {
            run.note = String(kWaitsForSignIn);
        } else {
            run.note = client.GetNotice().empty() ? order.note : client.GetNotice();
        }
        for (; _taken < order.variants.size(); ++_taken) {
            ArtGenVariant variant = order.variants[_taken];
            if (!run.setName.empty()) {
                auto copy = CopyIntoJob(variant, appRoot, StringView(run.setName), StringView(run.jobName));
                if (!copy) {
                    LOG_WARNING("ArtGen GPU: a file of the set '{}' is not taken: {}", run.setName, copy.error());
                    _copyError = std::move(copy.error());
                    continue;
                }
                variant = std::move(*copy);
            }
            add(std::move(variant));
        }
        switch (order.phase) {
            case ArtGenGpuPhase::Sending:
            case ArtGenGpuPhase::Queued:
                run.state = ArtGenRunState::Queued;
                return false;
            case ArtGenGpuPhase::Running:
            case ArtGenGpuPhase::Fetching:
                run.state = ArtGenRunState::Running;
                return false;
            case ArtGenGpuPhase::Done:
                run.state = ArtGenRunState::Done;
                if (!run.setName.empty() && run.variants.empty() && !_copyError.empty()) {
                    run.state = ArtGenRunState::Failed;
                }
                run.error = run.state == ArtGenRunState::Failed ? _copyError : order.error;
                break;
            case ArtGenGpuPhase::Canceled:
                run.state = ArtGenRunState::Cancelled;
                run.error = order.error;
                break;
            case ArtGenGpuPhase::None:
            case ArtGenGpuPhase::Failed:
                run.state = ArtGenRunState::Failed;
                run.error = order.error;
                break;
        }
        run.note.clear();
        run.ahead.reset();
        run.percent.reset();
        return true;
    }

    Optional<ArtGenGpuFound> ArtGenGpuRun::FindOrder(bool idle) {
        const ArtGenGpuOrderView& order = client.GetOrder();
        const bool open = IsOpen(order.phase);
        // The pictures of the last order are shown again while nothing else is; those of a set's job are in its manifest
        if (!open && !(order.phase == ArtGenGpuPhase::Done && idle && !order.variants.empty())) {
            return {};
        }
        ArtGenGpuFound found;
        found.open = open;
        found.run = RunOfContext(StringView(order.context), found.more);
        if (!open && !found.run.setName.empty()) {
            return {};
        }
        _taken = 0;
        _copyError.clear();
        _seenVersion.reset();
        return found;
    }

    void ArtGenGpuRun::TakeAll(FunctionRef<void(ArtGenVariant)> add) {
        const ArtGenGpuOrderView& order = client.GetOrder();
        for (const ArtGenVariant& variant : order.variants) {
            add(variant);
        }
        _taken = order.variants.size();
    }

    void ArtGenGpuRun::AddState(ArtGenStateAnswer& state) const {
        state.service.providers.push_back(MakeArtGenProviderAnswer(row));

        ArtGenGpuStateAnswer& answer = state.gpu.emplace();
        answer.machine = String(EnumUtils<ArtGenGpuMachine>::ToString(client.GetMachine()));
        answer.machineNote = client.GetMachineNote();
        answer.notice = client.GetNotice().empty() ? client.GetStoreNotice() : client.GetNotice();
        answer.reason = row.reason;
        answer.state = row.state;
        if (!url.empty()) {
            answer.url = url;
        }
        const ArtGenGpuOrderView& order = client.GetOrder();
        if (order.phase == ArtGenGpuPhase::None) {
            return;
        }
        ArtGenGpuOrderAnswer& item = answer.order.emplace();
        item.ahead = order.ahead;
        item.cancelRequested = order.cancelRequested;
        item.error = order.error;
        item.id = order.id;
        item.note = order.note;
        item.percent = order.percent;
        item.phase = String(EnumUtils<ArtGenGpuPhase>::ToString(order.phase));
        item.skippedFiles = order.skippedFiles;
    }

    void ArtGenSession::EnableGpu(UniquePtr<IArtGenGpuTransport> transport, const Path& userDirectory, Path engineFolder) {
        if (_gpu) {
            return;
        }
        _gpu = MakeUnique<ArtGenGpuRun>(std::move(transport), userDirectory, std::move(engineFolder));
        if (auto kept = ReadArtGenTarget(userDirectory); !kept) {
            LOG_WARNING("ArtGen: {}", kept.error());
        } else if (*kept && !_chosenTarget && (**kept == ArtGenTarget::Gpu || _localService)) {
            _chosenTarget = **kept;
        }
        if (auto login = ReadArtGenGpuLogin(userDirectory); !login) {
            LOG_WARNING("ArtGen GPU: {}", login.error());
            _gpu->loginNotice = std::move(login.error());
        } else if (*login) {
            _gpu->url = (*login)->url;
            _gpu->client.SetLogin(std::move(*login));
        }
        _gpu->RefreshRow();
        ReadGpuCatalog();
        BindGpuProject();
        ++_version;
    }

    void ArtGenSession::SetLocalServiceAvailable(bool available) {
        if (_localService != available) {
            _localService = available;
            ++_version;
        }
    }

    void ArtGenSession::SetTarget(ArtGenTarget target) {
        if (_chosenTarget == target) {
            return;
        }
        _chosenTarget = target;
        ++_version;
        if (!_gpu) {
            return;
        }
        if (auto written = WriteArtGenTarget(_gpu->userDirectory, target); !written) {
            LOG_WARNING("ArtGen: the default is kept until the editor closes: {}", written.error());
        }
    }

    ArtGenTarget ArtGenSession::GetTarget() const {
        if (!_gpu) {
            return ArtGenTarget::Service;
        }
        return _chosenTarget.value_or(_localService ? ArtGenTarget::Service : ArtGenTarget::Gpu);
    }

    std::expected<void, String> ArtGenSession::SignInGpu(StringView url, const TodoSecret& token) {
        if (!_gpu) {
            return std::unexpected(String("My GPU machine is not available here"));
        }
        if (auto signedIn = _gpu->SignIn(url, token); !signedIn) {
            return std::unexpected(signedIn.error());
        }
        SyncGpuRun();
        AskGpuFrame();
        return {};
    }

    std::expected<void, String> ArtGenSession::SignOutGpu() {
        if (!_gpu) {
            return std::unexpected(String("My GPU machine is not available here"));
        }
        if (auto signedOut = _gpu->SignOut(); !signedOut) {
            return std::unexpected(signedOut.error());
        }
        SyncGpuRun();
        return {};
    }

    void ArtGenSession::RefreshGpuStatus() {
        if (_gpu) {
            _gpu->client.RefreshStatus();
            AskGpuFrame();
        }
    }

    void ArtGenSession::TickGpu(std::chrono::steady_clock::time_point now) {
        if (!_gpu) {
            return;
        }
        // A service that went away leaves its report behind
        if (!_gpu->filesListed && !IsServiceConnected()) {
            ReadGpuCatalog();
        }
        BindGpuProject();
        if (_gpu->bound) {
            _gpu->client.Tick(now);
        }
        SyncGpuRun();
        PumpSets();
    }

    Optional<std::chrono::steady_clock::time_point> ArtGenSession::GetNextGpuRequestTime() const {
        if (!_gpu || !_gpu->bound) {
            return {};
        }
        return _gpu->client.GetNextRequestTime();
    }

    void ArtGenSession::SuspendGpu() {
        if (_gpu) {
            _gpu->client.Suspend();
        }
    }

    const ArtGenGpuClient* ArtGenSession::GetGpuClient() const {
        return _gpu ? &_gpu->client : nullptr;
    }

    const ArtGenOrderPictureCache* ArtGenSession::GetGpuPictureCache() const {
        return _gpu ? &_gpu->pictures : nullptr;
    }

    StringView ArtGenSession::GetGpuAddress() const {
        return _gpu ? StringView(_gpu->url) : StringView();
    }

    void ArtGenSession::AskGpuFrame() const {
        if (_gpu) {
            CoreManager::GetFrameDemand().Request();
        }
    }

    void ArtGenSession::BindGpuProject() {
        // A run of the service that outlived a switch of the root ends first: the order found takes its place
        if (!_gpu || _gpu->bound || IsRunInWork()) {
            return;
        }
        _gpu->client.SetProject(Path(StringView(_appRoot)));
        _gpu->bound = true;
        ReattachGpuOrder();
    }

    void ArtGenSession::ReattachGpuOrder() {
        Optional<ArtGenGpuFound> found = _gpu->FindOrder(_run.state == ArtGenRunState::Idle);
        if (!found) {
            return;
        }
        const bool more = found->more;
        ArtGenRun run = std::move(found->run);
        run.id = _nextId++;
        if (!found->open) {
            run.state = ArtGenRunState::Done;
            _run = std::move(run);
            _gpu->TakeAll([this](ArtGenVariant variant) { AddRunVariant(std::move(variant)); });
            ++_version;
            return;
        }
        run.state = ArtGenRunState::Queued;
        if (!run.setName.empty()) {
            ArtGenSet* set = MutableSet(run.setName);
            ArtGenSetJob* job = set != nullptr ? FindJob(*set, StringView(run.jobName)) : nullptr;
            if (job == nullptr) {
                // The set is gone: the order's files are shown as those of a single run
                run.setName.clear();
                run.jobName.clear();
            } else {
                // Read from disk as cancelled, or as done for a run of further variants: its order goes on
                job->state = ArtGenSetJobState::Running;
                job->error.clear();
                if (more && run.seed) {
                    job->more = ArtGenSetMore{*run.seed, run.count};
                }
                set->target = ArtGenTarget::Gpu;
                run.outDir = OutDirOf(set->name, job->name);
                run.name = job->name;
                SaveSet(*set);
            }
        }
        if (_run.setName.empty() && _run.id != 0) {
            _lastSingleRun = std::move(_run);
        }
        _run = std::move(run);
        ++_version;
        SyncGpuRun();
    }

    std::expected<void, String> ArtGenSession::SubmitGpuRun(const ArtGenRun& run, bool more) {
        if (auto submitted = _gpu->Submit(StringView(_appRoot), run, more); !submitted) {
            return std::unexpected(submitted.error());
        }
        AskGpuFrame();
        return {};
    }

    void ArtGenSession::ReadGpuCatalog() {
        if (!_gpu || IsServiceConnected()) {
            return;
        }
        ArtGenGpuCatalog catalog = ReadArtGenGpuCatalog(Path(StringView(_appRoot)), _gpu->engineFolder);
        _status.presets = std::move(catalog.presets);
        _status.workflows = std::move(catalog.workflows);
        // The next report of a service is read whatever it said the last time
        _catalogPresets.clear();
        _catalogWorkflows.clear();
        _gpu->filesListed = true;
        ++_version;
    }

    void ArtGenSession::SyncGpuRun() {
        if (!_gpu || !_gpu->Poll()) {
            return;
        }
        ++_version;
        if (!_gpu->bound || _run.target != ArtGenTarget::Gpu || !IsRunInWork()) {
            return;
        }
        if (_gpu->Follow(_run, Path(StringView(_appRoot)), [this](ArtGenVariant variant) { AddRunVariant(std::move(variant)); })) {
            EndSetJob("cancelled");
            PumpSets();
        }
    }

}  // namespace BECore
