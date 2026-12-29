#include <BECore/Control/JsonTape.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuRun.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <chrono>
#include <random>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        constexpr StringView kDraftName = "draft";
        constexpr StringView kCancelledReason = "cancelled";
        // The range the service draws its own first seed from (tools/artgen/artgen_service.py)
        constexpr int64_t kSeedRange = int64_t{1} << 32;
        // Default names tried (`-2`, `-3`, ...) before EnqueueSet gives up; a person cannot queue this many sets in one second
        constexpr int32_t kMaxNameAttempts = 100;
        // Draws of a fresh seed for a more-run before the call gives up; the range is 2^32 wide, so a second draw is already a rarity
        constexpr int32_t kMaxSeedDraws = 16;

        int64_t DrawSeed() {
            std::random_device device;
            return std::uniform_int_distribution<int64_t>(0, kSeedRange - 1)(device);
        }

        ArtGenSetJob* FirstPending(ArtGenSet& set) {
            const auto it = std::find_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.state == ArtGenSetJobState::Pending; });
            return it == set.jobs.end() ? nullptr : &*it;
        }

        void MarkCancelled(ArtGenSetJob& job) {
            EndArtGenJob(job, ArtGenSetJobState::Cancelled, kCancelledReason);
        }

    }  // namespace

    void ArtGenSession::SetAppRoot(StringView root) {
        if (StringView(_appRoot) == root) {
            return;
        }
        // The order of an app left stays in its file and becomes the run again when the root comes back
        if (_run.target == ArtGenTarget::Gpu && IsRunInWork()) {
            _run = ArtGenRun{};
        }
        // The last chance of a set whose manifest is behind: the sets of this root are dropped below
        for (ArtGenSet& set : _sets) {
            if (!set.unsaved.empty()) {
                SaveSet(set);
            }
        }
        _manifestRetry.reset();
        _appRoot = String(root);
        _inbox.SetRoot(StringView(_appRoot));
        _sets.clear();
        _setQueue.clear();
        if (!_appRoot.empty()) {
            _sets = LoadSets(RootPath(_appRoot));
        }
        if (_gpu) {
            _gpu->bound = false;
            ReadGpuCatalog();
            BindGpuProject();
        }
        ++_version;
    }

    bool ArtGenSession::IsBusy() const {
        return IsRunInWork() || std::any_of(_sets.begin(), _sets.end(), [this](const ArtGenSet& set) { return IsActive(set) && !WaitsForProvider(set); });
    }

    const ArtGenSet* ArtGenSession::FindSet(StringView name) const {
        const auto it = std::find_if(_sets.begin(), _sets.end(), [&](const ArtGenSet& set) { return StringView(set.name) == name; });
        return it == _sets.end() ? nullptr : &*it;
    }

    ArtGenSet* ArtGenSession::MutableSet(StringView name) {
        const auto it = std::find_if(_sets.begin(), _sets.end(), [&](const ArtGenSet& set) { return StringView(set.name) == name; });
        return it == _sets.end() ? nullptr : &*it;
    }

    ArtGenSetJob* ArtGenSession::RunningJobOfRun(ArtGenSet*& set) {
        set = nullptr;
        if (_run.setName.empty()) {
            return nullptr;
        }
        set = MutableSet(_run.setName);
        ArtGenSetJob* job = set != nullptr ? FindJob(*set, _run.jobName) : nullptr;
        return job != nullptr && job->state == ArtGenSetJobState::Running ? job : nullptr;
    }

    void ArtGenSession::SaveSet(ArtGenSet& set) {
        const auto written = WriteManifest(RootPath(_appRoot), set);
        if (written) {
            if (!set.unsaved.empty()) {
                LOG_INFO("Art generation: the manifest of the set '{}' is written now", set.name);
                set.unsaved.clear();
                ++_version;
            }
            return;
        }
        if (set.unsaved != written.error()) {
            LOG_WARNING("Art generation: the manifest of the set '{}' was not written: {}", set.name, written.error());
            set.unsaved = written.error();
            ++_version;
            AskGpuFrame();  // the next frame starts the wait for another try
        }
    }

    void ArtGenSession::RetryUnsavedSets(std::chrono::steady_clock::time_point now) {
        const auto unsaved = [](const ArtGenSet& set) { return !set.unsaved.empty(); };
        if (std::none_of(_sets.begin(), _sets.end(), unsaved)) {
            _manifestRetry.reset();
            return;
        }
        if (_manifestRetry && now >= *_manifestRetry) {
            for (ArtGenSet& set : _sets) {
                if (unsaved(set)) {
                    SaveSet(set);
                }
            }
            _manifestRetry.reset();
            if (std::none_of(_sets.begin(), _sets.end(), unsaved)) {
                return;
            }
        }
        if (!_manifestRetry) {
            _manifestRetry = now + kArtGenManifestRetry;
        }
    }

    Optional<String> ArtGenSession::UnsavedOf(StringView name) const {
        const ArtGenSet* set = FindSet(name);
        if (set == nullptr || set->unsaved.empty()) {
            return {};
        }
        return set->unsaved;
    }

    void ArtGenSession::QueueSet(StringView name) {
        if (std::none_of(_setQueue.begin(), _setQueue.end(), [&](const String& queued) { return StringView(queued) == name; })) {
            _setQueue.push_back(String(name));
        }
        AskGpuFrame();
    }

    std::expected<String, String> ArtGenSession::EnqueueSet(ArtGenSetRequest request) {
        if (_appRoot.empty()) {
            return std::unexpected(String("no app root to keep the set in"));
        }
        const bool draft = !request.presetData.empty();
        if (draft) {
            if (auto shape = CheckArtGenPresetText(StringView(request.presetData)); !shape) {
                return std::unexpected(Format("the draft is not a preset: {}", shape.error()));
            }
            if (request.preset.empty()) {
                request.preset = String(kDraftName);
            }
        } else {
            if (request.preset.empty()) {
                return std::unexpected(String("no preset"));
            }
            if (const ArtGenPreset* known = FindPreset(request.preset); known != nullptr && !known->error.empty()) {
                return std::unexpected(Format("the preset '{}' is broken: {}", request.preset, known->error));
            }
        }
        if (request.count < 1 || request.count > kArtGenSetMaxCount) {
            return std::unexpected(Format("count must be 1 to {}", kArtGenSetMaxCount));
        }
        if (request.seed && *request.seed < 0) {
            return std::unexpected(String("seed must not be negative"));
        }
        if (auto subjects = CheckArtGenSubjects(request.subjects); !subjects) {
            return std::unexpected(subjects.error());
        }
        // The new set is cut and scaled as the old one is, so its object comes out the size of the row it replaces
        Optional<ArtGenSetProcessing> inherited;
        if (!request.frameOf.empty()) {
            const ArtGenSet* source = FindSet(request.frameOf);
            if (source == nullptr) {
                return std::unexpected(Format("'frameOf': no set named '{}'", request.frameOf));
            }
            if (source->kind != kKindImage) {
                return std::unexpected(Format("'frameOf': the set '{}' makes {}s, only an image set has a frame", request.frameOf, source->kind));
            }
            if (!source->processing) {
                return std::unexpected(
                    Format("'frameOf': the set '{}' has no frame yet: it is fixed at its first Accept all (and a set whose files are not trimmed, full frames, has none)", request.frameOf));
            }
            inherited = source->processing;
        }

        const auto target = TargetFor(request.target, StringView(ProviderOfPreset(StringView(request.presetData), StringView(request.preset))));
        if (!target) {
            return std::unexpected(target.error());
        }

        const auto now = std::chrono::system_clock::now();
        ArtGenSet set;
        set.target = *target;
        const auto taken = [&](const String& name) { return FindSet(name) != nullptr || !NewSetFolderFree(RootPath(_appRoot), name); };
        if (request.name.empty()) {
            // The name has a resolution of a second: a second set of the same preset in it takes the next number
            for (int32_t attempt = 1; attempt <= kMaxNameAttempts && (attempt == 1 || taken(set.name)); ++attempt) {
                set.name = DefaultArtGenSetName(StringView(request.preset), now, attempt);
            }
        } else {
            set.name = request.name;
        }
        if (!IsValidSpriteName(set.name)) {
            return std::unexpected(String("a set name is 1 to 64 of A-Z a-z 0-9 _ -"));
        }
        if (taken(set.name)) {
            return std::unexpected(Format("a set named '{}' exists; give it another name", set.name));
        }
        set.created = ArtGenTimestamp(now);
        set.preset = request.preset;
        set.presetData = std::move(request.presetData);
        if (draft) {
            set.provider = ProviderOfPreset(StringView(set.presetData), StringView(set.preset));
            JsonTape tape;
            if (tape.Parse(StringView(set.presetData))) {
                set.priceFacts = ArtGenPriceFactsOf(JsonView(tape, 0));
            }
        }
        set.count = request.count;
        set.seed = request.seed ? *request.seed : DrawSeed();
        set.reference = std::move(request.reference);
        set.referenceNamedHere = true;
        // The catalog is empty until the service has polled, so this is a guess; StartJob and the first reported variant settle it
        set.kind = String(kKindImage);
        set.kind = KindOfSet(set);
        // Like the frame and the reference, the group is taken now: editing the preset later does not move the set's sprites
        const String group = request.atlas ? *request.atlas : AtlasOf(StringView(set.presetData), StringView(set.preset));
        if (!group.empty()) {
            if (!IsValidSpriteName(group)) {
                return std::unexpected(String("'atlas' is an atlas group name of 1 to 64 of A-Z a-z 0-9 _ -, or \"\" for none"));
            }
            if (set.kind != kKindImage) {
                if (request.atlas) {
                    return std::unexpected(Format("'atlas': the preset '{}' makes {}s, only an image set can have an atlas", request.preset, set.kind));
                }
            } else {
                set.atlas = group;
            }
        }
        if (inherited) {
            if (set.kind != kKindImage) {
                return std::unexpected(Format("'frameOf': the preset '{}' makes {}s, only an image set takes a frame", request.preset, set.kind));
            }
            set.processing = inherited;
        }
        for (ArtGenSubject& subject : request.subjects) {
            ArtGenSetJob job;
            job.name = std::move(subject.name);
            job.subject = std::move(subject.subject);
            set.jobs.push_back(std::move(job));
        }
        if (auto written = WriteManifest(RootPath(_appRoot), set); !written) {
            return std::unexpected(Format("the set cannot be kept: {}", written.error()));
        }
        // A server that took no orders may take them now
        if (set.target == ArtGenTarget::Gpu && _gpu->client.GetLink() == ArtGenGpuLink::NoOrders) {
            RefreshGpuStatus();
        }
        QueueSet(set.name);
        String name = set.name;
        _sets.push_back(std::move(set));
        ++_version;
        return name;
    }

    String ArtGenSession::KindOfSet(const ArtGenSet& set) const {
        if (!set.presetData.empty()) {
            JsonTape tape;
            String kind = tape.Parse(StringView(set.presetData)) ? KindOfContent(JsonView(tape, 0)) : String();
            return kind.empty() ? set.kind : kind;
        }
        const ArtGenPreset* known = FindPreset(set.preset);
        return known != nullptr ? known->kind : set.kind;
    }

    StringView ArtGenSession::ProviderOfSet(const ArtGenSet& set) const {
        if (set.target == ArtGenTarget::Gpu) {
            return kArtGenGpuProvider;
        }
        if (!set.presetData.empty()) {
            return set.provider;
        }
        const ArtGenPreset* saved = FindPreset(set.preset);
        return saved != nullptr ? StringView(saved->provider) : kArtGenDefaultProvider;
    }

    bool ArtGenSession::CanTellProviderOf(const ArtGenSet& set) const {
        // A service that lists providers but no preset yet has not looked at the game (its first poll): whose a name is cannot be told
        return !set.presetData.empty() || _status.providers.empty() || !_status.presets.empty();
    }

    bool ArtGenSession::CanStartJobOf(const ArtGenSet& set) const {
        if (set.target == ArtGenTarget::Gpu) {
            return _gpu && _gpu->bound && IsProviderReady(kArtGenGpuProvider);
        }
        return CanTellProviderOf(set) && IsProviderReady(ProviderOfSet(set));
    }

    bool ArtGenSession::WaitsForProvider(const ArtGenSet& set) const {
        if (set.target == ArtGenTarget::Gpu) {
            return !IsProviderReady(kArtGenGpuProvider);
        }
        // With no service nobody can say what is ready, and the set goes as soon as one polls
        return IsServiceConnected() && CanTellProviderOf(set) && !IsProviderReady(ProviderOfSet(set));
    }

    void ArtGenSession::PumpSets() {
        if (IsRunInWork()) {
            return;
        }
        for (size_t index = 0; index < _setQueue.size();) {
            ArtGenSet* set = MutableSet(_setQueue[index]);
            ArtGenSetJob* job = set != nullptr ? FirstPending(*set) : nullptr;
            if (job == nullptr) {
                _setQueue.erase(_setQueue.begin() + static_cast<ptrdiff_t>(index));
                continue;
            }
            // A job of the service needs one that polls and is not setting the generator up. A set whose provider is not ready keeps its
            // place (a job started then would only fail) and holds back no other
            const bool waits = set->target == ArtGenTarget::Service && (IsSetupBusy() || !IsServiceConnected());
            if (waits || !CanStartJobOf(*set)) {
                ++index;
                continue;
            }
            if (StartJob(*set, *job)) {
                return;
            }
        }
    }

    bool ArtGenSession::StartJob(ArtGenSet& set, ArtGenSetJob& job) {
        set.kind = KindOfSet(set);
        // A manifest travels with a copied project, and the service trusts the picture of a request: one read from disk stays in the app
        if (set.reference && !set.referenceNamedHere) {
            if (const Optional<StringView> outside = ArtGenReferenceOutside(StringView(_appRoot), *set.reference)) {
                const String reason = Format("the reference picture '{}' of artgen/out/{}/manifest.json is not inside the app: queue a new set with the picture", *outside, set.name);
                EndArtGenJob(job, ArtGenSetJobState::Failed, StringView(reason));
                SaveSet(set);
                ++_version;
                return false;
            }
        }
        ArtGenRun next;
        next.id = _nextId++;
        next.state = ArtGenRunState::Queued;
        next.preset = set.preset;
        next.presetData = set.presetData;
        next.subject = job.subject;
        // A more-run has its own count and fresh seed: the set's are the first run's
        next.count = job.more ? job.more->count : set.count;
        next.seed = job.more ? job.more->seed : set.seed;
        next.outDir = OutDirOf(set.name, job.name);
        next.name = job.name;
        next.setName = set.name;
        next.jobName = job.name;
        next.reference = set.reference;
        next.target = set.target;
        if (next.target == ArtGenTarget::Gpu) {
            if (auto sent = SubmitGpuRun(next, job.more.has_value()); !sent) {
                EndArtGenJob(job, ArtGenSetJobState::Failed, StringView(sent.error()));
                SaveSet(set);
                ++_version;
                return false;
            }
        }
        job.state = ArtGenSetJobState::Running;
        job.error.clear();
        if (_run.setName.empty() && _run.id != 0) {
            _lastSingleRun = std::move(_run);
        }
        _run = std::move(next);
        SaveSet(set);
        ++_version;
        return true;
    }

    void ArtGenSession::EndSetJob(StringView cancelReason) {
        ArtGenSet* set = nullptr;
        ArtGenSetJob* job = RunningJobOfRun(set);
        if (job == nullptr) {
            return;
        }
        switch (_run.state) {
            case ArtGenRunState::Done:
                EndArtGenJob(*job, ArtGenSetJobState::Done, {});
                break;
            case ArtGenRunState::Failed:
                EndArtGenJob(*job, ArtGenSetJobState::Failed, StringView(_run.error));
                break;
            case ArtGenRunState::Cancelled:
                EndArtGenJob(*job, ArtGenSetJobState::Cancelled, cancelReason);
                break;
            default:
                return;
        }
        SaveSet(*set);
        ++_version;
    }

    void ArtGenSession::RecordSetImage(const ArtGenVariant& variant) {
        ArtGenSet* set = nullptr;
        ArtGenSetJob* job = RunningJobOfRun(set);
        if (job == nullptr) {
            return;
        }
        // What the service made is the truth about the set's kind, whatever the catalog said when the set was queued
        if (variant.kind != set->kind) {
            set->kind = variant.kind;
            ++_version;
        }
        const Path folder = SetFolder(RootPath(_appRoot), set->name);
        ArtGenSetVariant entry;
        entry.seed = variant.seed;
        entry.file = RelativeToSet(folder, variant.path);
        entry.provenance = variant.provenancePath.empty() ? String() : RelativeToSet(folder, variant.provenancePath);
        entry.kind = variant.kind;
        const auto same = std::find_if(job->variants.begin(), job->variants.end(), [&](const ArtGenSetVariant& known) { return known.seed == variant.seed; });
        if (same != job->variants.end()) {
            *same = std::move(entry);
        } else {
            job->variants.push_back(std::move(entry));
        }
        SaveSet(*set);
    }

    ArtGenSetEdit ArtGenSession::CancelJob(StringView setName, StringView jobName) {
        ArtGenSet* set = MutableSet(setName);
        ArtGenSetJob* job = set != nullptr ? FindJob(*set, jobName) : nullptr;
        if (job == nullptr) {
            return ArtGenSetEdit::NoSet;
        }
        if (job->state == ArtGenSetJobState::Pending) {
            MarkCancelled(*job);
            SaveSet(*set);
            ++_version;
        } else if (job->state == ArtGenSetJobState::Running && StringView(_run.setName) == setName && StringView(_run.jobName) == jobName) {
            Cancel();
        }
        return ArtGenSetEdit::Ok;
    }

    ArtGenSetEdit ArtGenSession::CancelSet(StringView setName) {
        ArtGenSet* set = MutableSet(setName);
        if (set == nullptr) {
            return ArtGenSetEdit::NoSet;
        }
        // The pending jobs first, so the end of the running one finds nothing of this set to start
        bool changed = false;
        for (ArtGenSetJob& job : set->jobs) {
            if (job.state == ArtGenSetJobState::Pending) {
                MarkCancelled(job);
                changed = true;
            }
        }
        if (changed) {
            SaveSet(*set);
            ++_version;
        }
        ArtGenSet* running = nullptr;
        if (RunningJobOfRun(running) != nullptr && running == set) {
            Cancel();
        }
        return ArtGenSetEdit::Ok;
    }

    ArtGenSetEdit ArtGenSession::RetryJobs(StringView setName, StringView jobName) {
        ArtGenSet* set = MutableSet(setName);
        if (set == nullptr || (!jobName.empty() && FindJob(*set, jobName) == nullptr)) {
            return ArtGenSetEdit::NoSet;
        }
        // A set with no job waiting goes to the end of the line, behind the sets queued since
        if (FirstPending(*set) == nullptr) {
            _setQueue.erase(std::remove_if(_setQueue.begin(), _setQueue.end(), [&](const String& queued) { return StringView(queued) == setName; }), _setQueue.end());
        }
        bool changed = false;
        for (ArtGenSetJob& job : set->jobs) {
            const bool ended = job.state == ArtGenSetJobState::Failed || job.state == ArtGenSetJobState::Cancelled;
            if (!ended || (!jobName.empty() && StringView(job.name) != jobName)) {
                continue;
            }
            // Nothing of the earlier try is kept: the new one writes the same files under the same seeds
            job.state = ArtGenSetJobState::Pending;
            job.error.clear();
            job.variants.clear();
            job.pick.reset();
            job.accepted.reset();
            changed = true;
        }
        if (changed) {
            QueueSet(set->name);
            SaveSet(*set);
            ++_version;
        }
        return ArtGenSetEdit::Ok;
    }

    std::expected<ArtGenMoreAnswer, ControlError> ArtGenSession::MoreVariants(StringView setName, int32_t count, Optional<int64_t> seed, const Vector<String>& jobNames) {
        ArtGenSet* set = MutableSet(setName);
        if (set == nullptr) {
            return std::unexpected(MakeError(kNoSetCode, Format("no set named '{}'", setName)));
        }
        if (count < 1 || count > kArtGenSetMaxCount) {
            return std::unexpected(InvalidParams(Format("count must be 1 to {}", kArtGenSetMaxCount)));
        }
        if (seed && *seed < 0) {
            return std::unexpected(InvalidParams("seed must not be negative"));
        }
        for (const String& name : jobNames) {
            if (FindJob(*set, StringView(name)) == nullptr) {
                return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' in a set named '{}'", name, setName)));
            }
        }
        if (IsActive(*set)) {
            return std::unexpected(MakeError(kBusyCode, Format("the set '{}' still has jobs to run; wait for it or cancel them", setName)));
        }

        Vector<ArtGenSetJob*> rows;
        Vector<ArtGenMoreSkippedAnswer> skipped;
        Vector<String> skippedText;
        for (ArtGenSetJob& job : set->jobs) {
            if (!jobNames.empty() && std::none_of(jobNames.begin(), jobNames.end(), [&](const String& name) { return name == job.name; })) {
                continue;
            }
            if (const char* reason = ArtGenMoreSkipReason(job, count)) {
                ArtGenMoreSkippedAnswer item;
                item.job = job.name;
                item.reason = String(reason);
                skipped.push_back(std::move(item));
                skippedText.push_back(Format("{} ({})", job.name, reason));
                continue;
            }
            rows.push_back(&job);
        }
        if (rows.empty()) {
            String reason = "nothing to run";
            AppendNames(reason, "left out", skippedText);
            return std::unexpected(InvalidParams(reason));
        }

        // One seed for the rows of the call keeps their look together; the images are on seed + i, which must meet no variant a row has
        int64_t first = 0;
        if (seed) {
            first = *seed;
            for (const ArtGenSetJob* row : rows) {
                if (!ArtGenSeedRangeFree(*row, first, count)) {
                    return std::unexpected(InvalidParams(Format("the {} seeds from {} meet a variant of the job '{}'", count, first, row->name)));
                }
            }
        } else {
            bool drawn = false;
            for (int32_t attempt = 0; attempt < kMaxSeedDraws && !drawn; ++attempt) {
                first = DrawSeed();
                drawn = std::all_of(rows.begin(), rows.end(), [&](const ArtGenSetJob* row) { return ArtGenSeedRangeFree(*row, first, count); });
            }
            if (!drawn) {
                return std::unexpected(InvalidParams(String("no fresh seed was found; give a 'seed'")));
            }
        }

        ArtGenMoreAnswer reply;
        for (ArtGenSetJob* row : rows) {
            row->state = ArtGenSetJobState::Pending;
            row->error.clear();
            row->more = ArtGenSetMore{first, count};
            reply.jobs.push_back(row->name);
        }
        QueueSet(set->name);
        SaveSet(*set);
        ++_version;
        reply.set = set->name;
        reply.seed = first;
        reply.count = count;
        reply.skipped = std::move(skipped);
        reply.unsaved = UnsavedOf(StringView(set->name));
        return reply;
    }

}  // namespace BECore
