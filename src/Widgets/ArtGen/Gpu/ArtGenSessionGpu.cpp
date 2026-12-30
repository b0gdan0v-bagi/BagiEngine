#include <BECore/GameManager/CoreManager.h>
#include <BECore/Time/FrameDemand.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuCatalog.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuRun.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <Widgets/ArtGen/Sources/ArtGenSources.h>

namespace BECore {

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
            // An order read late becomes the run only while no run is in work, as at BindGpuProject()
            _gpu->client.Tick(now, !IsRunInWork());
            if (_gpu->client.TakeRestored()) {
                ReattachGpuOrder();
            }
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

    const ArtGenGpuRun* ArtGenSession::GetGpuRun() const {
        return _gpu.get();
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
        NoteGpuOrderTaken();
        if (!_gpu->bound || _run.target != ArtGenTarget::Gpu || !IsRunInWork()) {
            return;
        }
        if (_gpu->Follow(_run, Path(StringView(_appRoot)), [this](ArtGenVariant variant) { AddRunVariant(std::move(variant)); })) {
            EndSetJob("cancelled");
            PumpSets();
        }
    }

    void ArtGenSession::NoteGpuOrderTaken() {
        const ArtGenGpuOrderView& order = _gpu->client.GetOrder();
        // Until the client is bound again its order is of the project left, and the inbox is of the new one
        if (!_gpu->bound || order.phase != ArtGenGpuPhase::Done || order.id.empty() || _inbox.State().IsFetched(StringView(order.id))) {
            return;
        }
        // So the inbox's reader does not download it again, also after the person deleted its files
        if (const auto noted = _inbox.NoteFetched(StringView(order.id)); !noted) {
            LOG_WARNING("ArtGen GPU: the order {} is not noted as taken: {}", order.id, noted.error());
        }
    }

}  // namespace BECore
