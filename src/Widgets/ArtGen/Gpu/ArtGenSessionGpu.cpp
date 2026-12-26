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

    void AddArtGenGpuState(const ArtGenSessionGpu& gpu, ArtGenStateAnswer& state) {
        state.service.providers.push_back(MakeArtGenProviderAnswer(gpu.row));

        ArtGenGpuStateAnswer& answer = state.gpu.emplace();
        answer.machine = String(EnumUtils<ArtGenGpuMachine>::ToString(gpu.client.GetMachine()));
        answer.machineNote = gpu.client.GetMachineNote();
        answer.notice = gpu.client.GetNotice().empty() ? gpu.client.GetStoreNotice() : gpu.client.GetNotice();
        answer.reason = gpu.row.reason;
        answer.state = gpu.row.state;
        if (!gpu.url.empty()) {
            answer.url = gpu.url;
        }
        const ArtGenGpuOrderView& order = gpu.client.GetOrder();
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
        _gpu = MakeUnique<ArtGenSessionGpu>(std::move(transport), userDirectory, std::move(engineFolder));
        _gpu->row = MakeRow();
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
        RefreshGpuRow();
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
        auto address = CheckArtGenGpuAddress(url);
        if (!address) {
            return std::unexpected(address.error());
        }
        ArtGenGpuLogin login;
        login.url = std::move(*address);
        login.token = token;
        if (auto old = ReadArtGenGpuLogin(_gpu->userDirectory); old && *old) {
            login.extra = std::move((*old)->extra);
        }
        if (auto written = WriteArtGenGpuLogin(_gpu->userDirectory, login); !written) {
            return std::unexpected(written.error());
        }
        _gpu->url = login.url;
        _gpu->loginNotice.clear();
        _gpu->client.SetLogin(std::move(login));
        SyncGpuRun();
        AskGpuFrame();
        return {};
    }

    std::expected<void, String> ArtGenSession::SignOutGpu() {
        if (!_gpu) {
            return std::unexpected(String("My GPU machine is not available here"));
        }
        if (auto removed = DeleteArtGenGpuLogin(_gpu->userDirectory); !removed) {
            return std::unexpected(removed.error());
        }
        _gpu->url.clear();
        _gpu->loginNotice.clear();
        _gpu->client.SetLogin({});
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
        const ArtGenGpuOrderView& order = _gpu->client.GetOrder();
        const bool open = IsOpen(order.phase);
        // The pictures of the last order are shown again while nothing else is; those of a set's job are in its manifest
        if (!open && !(order.phase == ArtGenGpuPhase::Done && _run.state == ArtGenRunState::Idle && !order.variants.empty())) {
            return;
        }
        bool more = false;
        ArtGenRun run = RunOfContext(StringView(order.context), more);
        if (!open && !run.setName.empty()) {
            return;
        }
        run.id = _nextId++;
        _gpu->taken = 0;
        _gpu->copyError.clear();
        _gpu->seenVersion.reset();
        if (!open) {
            run.state = ArtGenRunState::Done;
            run.variants = order.variants;
            run.image = static_cast<int32_t>(run.variants.size());
            _run = std::move(run);
            _gpu->taken = order.variants.size();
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
        if (_gpu->url.empty()) {
            return std::unexpected(String(kSignIn));
        }
        ArtGenOrderRequest request;
        request.appRoot = Path(StringView(_appRoot));
        request.engineRoot = _gpu->engineFolder;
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
        if (auto submitted = _gpu->client.Submit(std::move(ask)); !submitted) {
            return std::unexpected(submitted.error());
        }
        _gpu->taken = 0;
        _gpu->copyError.clear();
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

    void ArtGenSession::RefreshGpuRow() {
        ArtGenProvider& row = _gpu->row;
        const ArtGenGpuLink link = _gpu->client.GetLink();
        if (_gpu->url.empty()) {
            row.state = String(kArtGenGpuSignedOut);
            row.reason = _gpu->loginNotice.empty() ? String(kSignIn) : _gpu->loginNotice;
        } else if (link == ArtGenGpuLink::SignIn) {
            row.state = String(kArtGenGpuSignedOut);
            row.reason = String(kSignInAgain);
        } else if (link == ArtGenGpuLink::NoOrders) {
            row.state = String(kArtGenGpuNoOrders);
            row.reason = String(kNoOrdersReason);
        } else {
            row.state = String(kGeneratorReady);
            row.reason = _gpu->client.GetMachine() == ArtGenGpuMachine::Offline ? String(kArtGenGpuMachineOff) : String();
        }
    }

    void ArtGenSession::TakeGpuVariant(const ArtGenVariant& variant) {
        ArtGenVariant taken = variant;
        const bool job = !_run.setName.empty();
        if (job) {
            auto copy = CopyIntoJob(variant, Path(StringView(_appRoot)), StringView(_run.setName), StringView(_run.jobName));
            if (!copy) {
                LOG_WARNING("ArtGen GPU: a file of the set '{}' is not taken: {}", _run.setName, copy.error());
                _gpu->copyError = std::move(copy.error());
                return;
            }
            taken = std::move(*copy);
        }
        // One variant a seed: the first file of this run stands, and it replaces one that was kept from an earlier run
        const auto same = std::find_if(_run.variants.begin(), _run.variants.end(), [&](const ArtGenVariant& known) { return known.seed == taken.seed; });
        if (same != _run.variants.end()) {
            if (same - _run.variants.begin() >= _run.keptVariants) {
                return;
            }
            _run.variants.erase(same);
            --_run.keptVariants;
        }
        _run.variants.push_back(std::move(taken));
        _run.image = static_cast<int32_t>(_run.variants.size()) - _run.keptVariants;
        if (job) {
            RecordSetImage(_run.variants.back());
        }
    }

    void ArtGenSession::SyncGpuRun() {
        if (!_gpu) {
            return;
        }
        const uint32_t version = _gpu->client.GetVersion();
        if (_gpu->seenVersion == version) {
            return;
        }
        _gpu->seenVersion = version;
        RefreshGpuRow();
        ++_version;
        if (!_gpu->bound || _run.target != ArtGenTarget::Gpu || !IsRunInWork()) {
            return;
        }
        const ArtGenGpuOrderView& order = _gpu->client.GetOrder();
        _run.ahead = order.ahead;
        _run.percent = order.percent;
        _run.cancelRequested = order.cancelRequested;
        if (_gpu->url.empty()) {
            _run.note = String(kWaitsForSignIn);
        } else {
            _run.note = _gpu->client.GetNotice().empty() ? order.note : _gpu->client.GetNotice();
        }
        for (; _gpu->taken < order.variants.size(); ++_gpu->taken) {
            TakeGpuVariant(order.variants[_gpu->taken]);
        }
        switch (order.phase) {
            case ArtGenGpuPhase::Sending:
            case ArtGenGpuPhase::Queued:
                _run.state = ArtGenRunState::Queued;
                return;
            case ArtGenGpuPhase::Running:
            case ArtGenGpuPhase::Fetching:
                _run.state = ArtGenRunState::Running;
                return;
            case ArtGenGpuPhase::Done:
                _run.state = ArtGenRunState::Done;
                if (!_run.setName.empty() && _run.variants.empty() && !_gpu->copyError.empty()) {
                    _run.state = ArtGenRunState::Failed;
                }
                _run.error = _run.state == ArtGenRunState::Failed ? _gpu->copyError : order.error;
                break;
            case ArtGenGpuPhase::Canceled:
                _run.state = ArtGenRunState::Cancelled;
                _run.error = order.error;
                break;
            case ArtGenGpuPhase::None:
            case ArtGenGpuPhase::Failed:
                _run.state = ArtGenRunState::Failed;
                _run.error = order.error;
                break;
        }
        _run.note.clear();
        _run.ahead.reset();
        _run.percent.reset();
        EndSetJob("cancelled");
        PumpSets();
    }

}  // namespace BECore
