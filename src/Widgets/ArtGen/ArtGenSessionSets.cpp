#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenSessionGpu.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <chrono>
#include <random>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        constexpr StringView kDraftName = "draft";
        constexpr StringView kCancelledReason = "cancelled";
        constexpr StringView kStateActive = "Active";
        constexpr StringView kStateComplete = "Complete";
        // The range the service draws its own first seed from (tools/artgen/artgen_service.py)
        constexpr int64_t kSeedRange = int64_t{1} << 32;
        // Default names tried (`-2`, `-3`, ...) before EnqueueSet gives up; a person cannot queue this many sets in one second
        constexpr int32_t kMaxNameAttempts = 100;
        // Draws of a fresh seed for a more-run before the call gives up; the range is 2^32 wide, so a second draw is already a rarity
        constexpr int32_t kMaxSeedDraws = 16;

        Path RootPath(const String& root) {
            return Path(StringView(root));
        }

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

        /// What `artgen_set` and `artgen_state` call a set: Active while a job is Pending or Running, else Complete
        StringView StateNameOf(const ArtGenSet& set) {
            return IsActive(set) ? kStateActive : kStateComplete;
        }

        int32_t AcceptedCount(const ArtGenSet& set) {
            return static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.accepted.has_value(); }));
        }

        String TextOfPath(const Path& path) {
            return String(path.View());
        }

        bool FileExists(const Path& path) {
            if (path.Empty()) {
                return false;
            }
            const auto info = GetFileInfo(path);
            return info && info->kind == FileKind::File;
        }

        /// "label: a, b"; nothing when @p names is empty. The parts are joined with "; "
        void AppendNames(String& text, StringView label, const Vector<String>& names) {
            if (names.empty()) {
                return;
            }
            String joined;
            for (const String& name : names) {
                joined += joined.empty() ? name : Format(", {}", name);
            }
            text += text.empty() ? Format("{}: {}", label, joined) : Format("; {}: {}", label, joined);
        }

        /// The seed Accept all writes for a job: its pick, else for images its first variant; none for a sound or a model with no pick (a
        /// person listens to the one and looks at the other)
        Optional<int64_t> CandidateSeedOf(const ArtGenSet& set, const ArtGenSetJob& job) {
            if (job.pick) {
                return job.pick;
            }
            if (StringView(set.kind) == kKindImage && !job.variants.empty()) {
                return job.variants.front().seed;
            }
            return std::nullopt;
        }

        /// The variant @p seed of a job of a set about to be written into the game, with the real paths of its files; the reason when it cannot be
        std::expected<ArtGenVariant, String> VariantToWrite(const Path& appRoot, const ArtGenSet& set, const ArtGenSetJob& job, int64_t seed) {
            const ArtGenSetVariant* picked = FindVariant(job, seed);
            if (picked == nullptr) {
                return std::unexpected(String("the pick is not one of its variants"));
            }
            if (picked->kind != set.kind) {
                return std::unexpected(Format("the picked variant is a {}, the set makes {}s", picked->kind, set.kind));
            }
            ArtGenVariant variant;
            variant.seed = picked->seed;
            variant.kind = picked->kind;
            const Path file = AbsoluteInSet(appRoot, set.name, picked->file);
            if (!FileExists(file)) {
                return std::unexpected(Format("the picked file '{}' is gone", picked->file));
            }
            variant.path = TextOfPath(file);
            if (!picked->provenance.empty()) {
                const Path provenance = AbsoluteInSet(appRoot, set.name, picked->provenance);
                if (!FileExists(provenance)) {
                    return std::unexpected(Format("the provenance file '{}' is gone", picked->provenance));
                }
                variant.provenancePath = TextOfPath(provenance);
            }
            return variant;
        }

        /// How a row of an image set is written: through the set's frame, or (a legacy set, or settings that change nothing) as the PNG is;
        /// it joins the atlas @p atlas of the set (empty: none), which is packed after the row unless @p deferPack
        ArtGenImagePlan PlanOf(const Optional<ArtGenSetProcessing>& processing, const String& atlas, bool deferPack) {
            ArtGenImagePlan plan;
            plan.atlas = atlas;
            plan.deferPack = deferPack;
            if (processing) {
                plan.settings = processing->settings;
                plan.frame = processing->frame;
            } else {
                plan.settings.trim = false;
                plan.settings.maxSize = 0;
            }
            return plan;
        }

        /// The subjects of the `subjects` param: one string of lines, or a list of strings (each may be a `name: subject` line) and
        /// `{name?, subject}` objects
        std::expected<Vector<ArtGenSubject>, String> SubjectsOf(JsonView params) {
            const Optional<JsonView> list = FindParam(params, "subjects");
            if (!list) {
                return std::unexpected(String("'subjects' is required: a string of lines, or a list of strings and {name, subject} objects"));
            }
            if (list->IsString()) {
                return ParseArtGenSubjects(StringView(GetParamString(params, "subjects").value_or(String())));
            }
            if (!list->IsArray()) {
                return std::unexpected(String("'subjects' must be a string of lines or a list"));
            }
            Vector<ArtGenSubject> subjects;
            int32_t index = 0;
            for (const JsonView item : list->Items()) {
                if (const Optional<String> line = AsString(item); line) {
                    auto parsed = ParseArtGenSubjects(StringView(*line));
                    if (!parsed) {
                        return std::unexpected(Format("subjects[{}]: {}", index, parsed.error()));
                    }
                    for (ArtGenSubject& subject : *parsed) {
                        subjects.push_back(std::move(subject));
                    }
                } else if (item.IsObject()) {
                    const auto text = GetParamString(item, "subject");
                    if (!text) {
                        return std::unexpected(Format("subjects[{}]: 'subject' (string) is required", index));
                    }
                    if (IsGiven(item, "name") && !GetParamString(item, "name")) {
                        return std::unexpected(Format("subjects[{}]: 'name' must be a string", index));
                    }
                    ArtGenSubject subject;
                    subject.subject = *text;
                    subject.name = IsGiven(item, "name") ? *GetParamString(item, "name") : ArtGenNameFromSubject(StringView(*text));
                    subjects.push_back(std::move(subject));
                } else {
                    return std::unexpected(Format("subjects[{}] must be a string or an object", index));
                }
                ++index;
            }
            return subjects;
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

    bool ArtGenSession::CanWriteKind(StringView kind) const {
        if (kind == kKindAudio) {
            return _soundAcceptor != nullptr;
        }
        return kind == kKindModel ? _modelAcceptor != nullptr : _acceptor != nullptr;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::WriteRow(const ArtGenVariant& variant, StringView name, const ArtGenImagePlan& plan) const {
        if (variant.IsAudio()) {
            return _soundAcceptor(variant, ArtGenSoundTarget{String(name), String()}, ArtGenSoundSettings{}, nullptr);
        }
        if (variant.IsModel()) {
            return _modelAcceptor(variant, name, nullptr);
        }
        return _acceptor(variant, name, plan, nullptr);
    }

    std::expected<Optional<ArtGenSetProcessing>, String> ArtGenSession::ProcessingOfSet(const ArtGenSet& set, const Path& root) const {
        // A legacy set's rows are full frames already: a frame now would make the next row differ in scale from the first
        if (set.processing || IsLegacyAccepted(set)) {
            return set.processing;
        }
        const ArtGenImageSettings settings = ImageSettingsOf(StringView(set.presetData), StringView(set.preset));
        if (settings.IsIdentity()) {
            return Optional<ArtGenSetProcessing>{};
        }
        if (_frameMeasurer == nullptr) {
            return std::unexpected(String("measuring the frame is not available here"));
        }
        // Every variant, not only the picks: a switch to any of them later must fit the frame, and one scale is what keeps the pieces in proportion
        Vector<String> files;
        for (const ArtGenSetJob& job : set.jobs) {
            if (job.state != ArtGenSetJobState::Done) {
                continue;
            }
            for (const ArtGenSetVariant& variant : job.variants) {
                const Path file = AbsoluteInSet(root, set.name, variant.file);
                if (variant.kind == kKindImage && FileExists(file)) {
                    files.push_back(TextOfPath(file));
                }
            }
        }
        auto frame = _frameMeasurer(files, settings);
        if (!frame) {
            return std::unexpected(frame.error());
        }
        return Optional<ArtGenSetProcessing>(ArtGenSetProcessing{settings, *frame});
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

    const ArtGenSet* ArtGenSession::FindNewerOwner(const ArtGenSet& set, const ArtGenSetJob& job) const {
        if (!job.accepted) {
            return nullptr;
        }
        bool laterInList = false;
        for (const ArtGenSet& other : _sets) {
            if (&other == &set) {
                laterInList = true;
                continue;
            }
            if (other.kind != set.kind) {
                continue;
            }
            for (const ArtGenSetJob& row : other.jobs) {
                if (!row.accepted || !IsSameArtGenName(row.accepted->as, job.accepted->as)) {
                    continue;
                }
                // Equal dates are the legacy case: an accept now takes a date strictly after the others' (NewAcceptDate), but a manifest written
                // before that rule can hold two within one second, and then the set later in the list is the newer
                if (row.accepted->date > job.accepted->date || (row.accepted->date == job.accepted->date && laterInList)) {
                    return &other;
                }
            }
        }
        return nullptr;
    }

    bool ArtGenSession::IsAnotherFileInApp(const ArtGenSet& set, const ArtGenSetJob& job) const {
        if (_installedCheck == nullptr || !job.accepted || !job.pick) {
            return false;
        }
        const ArtGenSetVariant* picked = BECore::FindVariant(job, *job.pick);
        if (picked == nullptr || picked->provenance.empty()) {
            return false;
        }
        const Path record = AbsoluteInSet(RootPath(_appRoot), set.name, picked->provenance);
        const Optional<bool> installed = _installedCheck(StringView(set.kind), StringView(job.accepted->as), record.View());
        return installed && !*installed;
    }

    String ArtGenSession::NewAcceptDate(const ArtGenSet& set, StringView name) const {
        // The dates are one format, so the text compares as the time does; a date of a hand-edited manifest that is not that format is not one
        StringView latest;
        for (const ArtGenSet& other : _sets) {
            if (&other == &set || other.kind != set.kind) {
                continue;
            }
            for (const ArtGenSetJob& row : other.jobs) {
                if (row.accepted && IsSameArtGenName(row.accepted->as, name) && StringView(row.accepted->date) > latest && ParseArtGenTimestamp(row.accepted->date)) {
                    latest = row.accepted->date;
                }
            }
        }
        return ArtGenAcceptDate(std::chrono::system_clock::now(), latest);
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

    void ArtGenSession::AppendUnsaved(ControlError& error, StringView name) const {
        if (const Optional<String> unsaved = UnsavedOf(name)) {
            error.message = Format("{}; manifest.json is not written: {}", error.message, *unsaved);
        }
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

    void ArtGenSession::NoteInboxPick(StringView set, StringView job, int64_t seed) {
        // The manifest has the pick already, so a state that cannot be written only keeps an old mark
        if (const auto noted = _inbox.NotePicked(set, job, seed); !noted) {
            LOG_WARNING("Art inbox: the pick of the job '{}' is not noted: {}", job, noted.error());
        }
        AskGpuFrame();  // the server's reader sends it
    }

    ArtGenSetEdit ArtGenSession::PickVariant(StringView setName, StringView jobName, int64_t seed, ArtGenSwitch* write) {
        ArtGenSet* set = MutableSet(setName);
        ArtGenSetJob* job = set != nullptr ? FindJob(*set, jobName) : nullptr;
        if (job == nullptr) {
            return ArtGenSetEdit::NoSet;
        }
        if (BECore::FindVariant(*job, seed) == nullptr) {
            return ArtGenSetEdit::NoVariant;
        }
        if (job->accepted && job->accepted->kept) {
            // A kept row is final; a manifest from before Keep trimmed the variants may still list others
            if (job->pick != seed) {
                return ArtGenSetEdit::NoVariant;
            }
            NoteInboxPick(setName, jobName, seed);
            return ArtGenSetEdit::Ok;
        }
        if (!IsLive(*job)) {
            BECore::PickVariant(*job, seed);
            SaveSet(*set);
            ++_version;
            NoteInboxPick(setName, jobName, seed);
            return ArtGenSetEdit::Ok;
        }
        // The row's own pick again writes only to bring it back after another accept of the name; a newer set's file is left alone
        if (job->pick == seed && (FindNewerOwner(*set, *job) != nullptr || !IsAnotherFileInApp(*set, *job))) {
            NoteInboxPick(setName, jobName, seed);
            return ArtGenSetEdit::Ok;
        }

        // The game holds the pick of a live row, so the manifest follows only a write that went through
        const auto fail = [&](String reason) {
            if (write != nullptr) {
                write->error = std::move(reason);
            }
            return ArtGenSetEdit::WriteFailed;
        };
        if (const ArtGenSet* newer = FindNewerOwner(*set, *job)) {
            return fail(Format("the app's '{}' comes from the set '{}' now, which accepted it later; switch it there", job->accepted->as, newer->name));
        }
        if (!CanWriteKind(StringView(set->kind))) {
            return fail(String("switching is not available here"));
        }
        const String name = job->accepted->as;
        if (!IsValidSpriteName(name)) {
            return fail(Format("the row was accepted as '{}', which is not a valid sprite, clip or model name", name));
        }
        const auto variant = VariantToWrite(RootPath(_appRoot), *set, *job, seed);
        if (!variant) {
            return fail(Format("the job '{}': {}", job->name, variant.error()));
        }
        auto answer = WriteRow(*variant, StringView(name), PlanOf(set->processing, set->atlas, false));
        if (!answer) {
            return fail(Format("the job '{}': {}; the row still names seed {}", job->name, answer.error().message, job->pick ? *job->pick : 0));
        }
        job->pick = seed;
        job->accepted->date = NewAcceptDate(*set, name);
        SaveSet(*set);
        ++_version;
        NoteInboxPick(setName, jobName, seed);
        if (write != nullptr) {
            write->answer = std::move(*answer);
        }
        return ArtGenSetEdit::Ok;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptSetVariant(StringView setName, StringView jobName, int64_t seed, StringView sprite) {
        return WriteSetVariant(setName, jobName, seed, sprite, nullptr);
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::WriteSetVariant(StringView setName, StringView jobName, int64_t seed, StringView sprite, SceneNode* node) {
        const ArtGenSet* set = FindSet(setName);
        const ArtGenSetJob* job = set != nullptr ? FindJob(*set, jobName) : nullptr;
        if (job == nullptr) {
            return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' in a set named '{}'", jobName, setName)));
        }
        if (BECore::FindVariant(*job, seed) == nullptr) {
            return std::unexpected(MakeError(kNoVariantCode, Format("the job '{}' has no variant of seed {}", jobName, seed)));
        }
        if (StringView(set->kind) != kKindImage) {
            const StringView thing = StringView(set->kind) == kKindAudio ? "sound" : "model";
            return std::unexpected(MakeError(kAcceptFailedCode, Format("the job '{}' makes {}s, and a {} is not a sprite", jobName, thing, thing)));
        }
        if (_acceptor == nullptr) {
            return std::unexpected(MakeError(kAcceptFailedCode, String("accepting is not available here")));
        }
        if (!IsValidSpriteName(sprite)) {
            return std::unexpected(MakeError(kAcceptFailedCode, Format("'{}' is not a sprite name", sprite)));
        }
        const auto variant = VariantToWrite(RootPath(_appRoot), *set, *job, seed);
        if (!variant) {
            return std::unexpected(MakeError(kAcceptFailedCode, Format("the job '{}': {}", jobName, variant.error())));
        }
        ArtGenImagePlan plan = PlanOf(set->processing, set->atlas, false);
        if (!set->processing && !IsLegacyAccepted(*set)) {
            // Not accepted as a whole yet: the preset's settings, a frame of this image's own. A legacy set keeps the identity plan
            plan.settings = ImageSettingsOf(StringView(set->presetData), StringView(set->preset));
        }
        return _acceptor(*variant, sprite, plan, node);
    }

    void ArtGenSession::RegisterSetControl(ControlService& service) {
        Register<&ArtGenSession::HandleEnqueue>(service, *this, "artgen_enqueue");
        Register<&ArtGenSession::HandleSet>(service, *this, "artgen_set");
        Register<&ArtGenSession::HandlePick>(service, *this, "artgen_pick");
        Register<&ArtGenSession::HandleRetry>(service, *this, "artgen_retry");
        Register<&ArtGenSession::HandleAcceptSet>(service, *this, "artgen_accept_set");
        Register<&ArtGenSession::HandleKeep>(service, *this, "artgen_keep");
        Register<&ArtGenSession::HandleMore>(service, *this, "artgen_more");

        service.DescribeMethod(
            "artgen_enqueue",
            ControlMethodInfo{
                "Queues a set: one preset applied to a list of subjects, one job each, run one after the other with the same first seed (so the style matches); answers at once",
                {ControlParamInfo{"preset", "string|object", true, "a preset name, or a preset object (a draft)"},
                 ControlParamInfo{"presetName", "string", false, "with a draft: the name it is shown under"},
                 ControlParamInfo{"subjects", "string|array", true,
                                  "one string with a job per line (`name: subject`, `#` comments), or a list of such strings and {name?, subject} objects; at most 64, names unique"},
                 ControlParamInfo{"count", "integer", false, "images per job, 1 to 16 (default 4)"},
                 ControlParamInfo{"seed", "integer", false, "the first seed of every job (default: drawn once and recorded in the set)"},
                 ControlParamInfo{"set", "string", false, "the set's name and folder under artgen/out, 1 to 64 of A-Z a-z 0-9 _ - (default <preset>-<date>-<time>)"},
                 ControlParamInfo{"frameOf", "string", false,
                                  "an image set that already has a frame (it is fixed at its first Accept all): this set is cut and scaled by the same frame, so a replacement of one row "
                                  "comes out the size of the others; refused when the set is unknown, no image set or has no frame"},
                 ControlParamInfo{"reference", "object", false,
                                  "{mode, image, weight?}: the picture every job's images start from or are drawn in the style of, or with mode source the one every job's model is made "
                                  "from (as artgen_generate's), kept in the set so Retry and more variants use it; a sound has none, so the jobs of such a set fail"},
                 ControlParamInfo{"atlas", "string", false,
                                  "an image set: the atlas group its sprites join, packed into assets/atlases/<group>.png (Accept all packs once); \"\" for none; missing takes the preset's "
                                  "atlas key at this call, and the set keeps it; refused for a sound or model set"},
                 ControlParamInfo{"provider", "string", false, "where every job runs, as for artgen_generate: \"gpu\" or \"comfyui\"; the set keeps it"}}});
        service.DescribeMethod("artgen_set", ControlMethodInfo{"One set as its manifest.json, plus state (Active while a job is pending or running, else Complete)",
                                                               {ControlParamInfo{"set", "string", true, "the set's name"}},
                                                               /*quiet=*/true});
        service.DescribeMethod("artgen_pick",
                               ControlMethodInfo{"Picks the variant of a job that Accept all takes (kept in the manifest); on a row already accepted and not kept it switches the app "
                                                 "to that variant (the same name; `switched` is the acceptor's answer), unless another set accepted that name later; a kept row takes no pick",
                                                 {ControlParamInfo{"set", "string", true, "the set's name"}, ControlParamInfo{"job", "string", true, "the job's name"},
                                                  ControlParamInfo{"seed", "integer", true, "the seed of one of the job's variants"}}});
        service.DescribeMethod("artgen_retry", ControlMethodInfo{"Puts the failed and cancelled jobs of a set (or one job) back to pending; what the earlier try made is forgotten",
                                                                 {ControlParamInfo{"set", "string", true, "the set's name"}, ControlParamInfo{"job", "string", false, "only this job"}}});
        service.DescribeMethod("artgen_accept_set", ControlMethodInfo{"Accepts the candidate of every job of a finished set into the app, as the job name (a sprite, a clip assets/artgen/<name>.wav "
                                                                      "or a model assets/artgen/<name>.glb): the pick, else for images the first variant "
                                                                      "(recorded as the pick); a sound or a model needs a pick on every row. The other variants stay switchable with artgen_pick; a "
                                                                      "kept row, and a row another set accepted under the same name later, "
                                                                      "are skipped; repeatable",
                                                                      {ControlParamInfo{"set", "string", true, "the set name; every job must be done (a sound or a model: and picked)"}}});
        service.DescribeMethod("artgen_keep",
                               ControlMethodInfo{"Keeps the choice of the live rows of a set (accepted, not kept), or of one job: the app keeps the picked variant for good, the job's other variants "
                                                 "leave the manifest and switching is refused after. Final: the way back is a new set. Nothing live to keep is invalid_params; a row another set "
                                                 "accepted under the same name later is not kept; refused with artgen_busy while the set has jobs to run",
                                                 {ControlParamInfo{"set", "string", true, "the set name"}, ControlParamInfo{"job", "string", false, "only this job"}}});
        service.DescribeMethod(
            "artgen_more",
            ControlMethodInfo{"Makes more variants for every done row of a finished set that is not kept, on one fresh seed, appended to the variants it has (the pick and the app are untouched; "
                              "the new ones are alternatives). Kept, failed, cancelled and full (64 variants) rows are left out and listed in `skipped`; nothing to run is invalid_params. "
                              "A new variant bigger than the frame of an accepted set cannot be switched to",
                              {ControlParamInfo{"set", "string", true, "the set name; refused with artgen_busy while it has jobs to run"},
                               ControlParamInfo{"count", "integer", false, "variants per row, 1 to 16 (default 1)"},
                               ControlParamInfo{"seed", "integer", false, "the first seed (default: drawn); its range must meet no variant of a row that runs"},
                               ControlParamInfo{"jobs", "array", false, "only these rows (names); an unknown name is artgen_no_set"}}});
    }

    std::expected<ArtGenEnqueueAnswer, ControlError> ArtGenSession::HandleEnqueue(JsonView params) {
        ArtGenSetRequest request;
        const Optional<JsonView> preset = FindParam(params, "preset");
        if (preset && preset->IsString()) {
            request.preset = StringOr(params, "preset");
        } else if (preset && preset->IsObject()) {
            request.presetData = SortedTextOf(*preset);
            request.preset = StringOr(params, "presetName");
        } else {
            return std::unexpected(InvalidParams("'preset' must be a name or a preset object"));
        }
        auto subjects = SubjectsOf(params);
        if (!subjects) {
            return std::unexpected(InvalidParams(subjects.error()));
        }
        request.subjects = std::move(*subjects);
        if (IsGiven(params, "count")) {
            const auto count = GetParamInt(params, "count");
            if (!count) {
                return std::unexpected(InvalidParams("'count' must be an integer"));
            }
            // Out of the range of int32_t is out of the allowed range too: EnqueueSet says so
            request.count = *count > kArtGenSetMaxCount || *count < 0 ? 0 : static_cast<int32_t>(*count);
        }
        if (IsGiven(params, "seed")) {
            request.seed = GetParamInt(params, "seed");
            if (!request.seed) {
                return std::unexpected(InvalidParams("'seed' must be an integer"));
            }
        }
        if (IsGiven(params, "set")) {
            const auto name = GetParamString(params, "set");
            if (!name || name->empty()) {
                return std::unexpected(InvalidParams("'set' must be a name of 1 to 64 of A-Z a-z 0-9 _ -"));
            }
            request.name = *name;
        }
        if (IsGiven(params, "frameOf")) {
            const auto frameOf = GetParamString(params, "frameOf");
            if (!frameOf || frameOf->empty()) {
                return std::unexpected(InvalidParams("'frameOf' must be the name of a set"));
            }
            request.frameOf = *frameOf;
        }
        if (IsGiven(params, "reference")) {
            auto reference = ReadArtGenReference(*FindParam(params, "reference"));
            if (!reference) {
                return std::unexpected(InvalidParams(reference.error()));
            }
            request.reference = std::move(*reference);
        }
        if (IsGiven(params, "atlas")) {
            const auto atlas = GetParamString(params, "atlas");
            if (!atlas || (!atlas->empty() && !IsValidSpriteName(StringView(*atlas)))) {
                return std::unexpected(InvalidParams("'atlas' must be an atlas group name (1 to 64 of A-Z a-z 0-9 _ -) or \"\" for none"));
            }
            request.atlas = *atlas;
        }
        const auto target = ReadTargetParam(params);
        if (!target) {
            return std::unexpected(InvalidParams(target.error()));
        }
        request.target = *target;
        auto name = EnqueueSet(std::move(request));
        if (!name) {
            return std::unexpected(InvalidParams(name.error()));
        }
        const ArtGenSet* set = FindSet(*name);
        ArtGenEnqueueAnswer reply;
        reply.set = *name;
        for (const ArtGenSetJob& job : set->jobs) {
            reply.jobs.push_back(job.name);
        }
        reply.seed = set->seed;
        reply.serviceConnected = IsServiceConnected();
        return reply;
    }

    // By hand: the answer is the manifest (`WriteArtGenSet`) with `state` added, and the manifest holds a draft's text
    std::expected<String, ControlError> ArtGenSession::HandleSet(JsonView params) {
        const auto name = GetParamString(params, "set");
        if (!name) {
            return std::unexpected(InvalidParams("'set' (string) is required"));
        }
        const ArtGenSet* set = FindSet(*name);
        if (set == nullptr) {
            return std::unexpected(MakeError(kNoSetCode, Format("no set named '{}'", *name)));
        }
        String reply;
        JsonWriter writer(reply);
        WriteArtGenSet(writer, *set, StateNameOf(*set), set->unsaved.empty() ? Optional<StringView>{} : Optional<StringView>(StringView(set->unsaved)));
        return reply;
    }

    std::expected<ArtGenPickAnswer, ControlError> ArtGenSession::HandlePick(JsonView params) {
        const auto set = GetParamString(params, "set");
        const auto job = GetParamString(params, "job");
        const auto seed = GetParamInt(params, "seed");
        if (!set || !job || !seed) {
            return std::unexpected(InvalidParams("'set' (string), 'job' (string) and 'seed' (integer) are required"));
        }
        ArtGenSwitch write;
        switch (PickVariant(*set, *job, *seed, &write)) {
            case ArtGenSetEdit::NoSet:
                return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' in a set named '{}'", *job, *set)));
            case ArtGenSetEdit::NoVariant: {
                const ArtGenSet* known = FindSet(*set);
                const ArtGenSetJob* row = known != nullptr ? FindJob(*known, *job) : nullptr;
                if (row != nullptr && row->accepted && row->accepted->kept) {
                    return std::unexpected(MakeError(kNoVariantCode, Format("the job '{}' is kept: its choice is final", *job)));
                }
                return std::unexpected(MakeError(kNoVariantCode, Format("the job '{}' has no variant of seed {}", *job, *seed)));
            }
            case ArtGenSetEdit::WriteFailed:
                return std::unexpected(MakeError(kAcceptFailedCode, write.error));
            case ArtGenSetEdit::Ok:
                break;
        }
        ArtGenPickAnswer reply;
        reply.set = *set;
        reply.job = *job;
        reply.pick = *seed;
        reply.switched = std::move(write.answer);
        reply.unsaved = UnsavedOf(*set);
        return reply;
    }

    std::expected<ArtGenRetryAnswer, ControlError> ArtGenSession::HandleRetry(JsonView params) {
        const auto set = GetParamString(params, "set");
        if (!set) {
            return std::unexpected(InvalidParams("'set' (string) is required"));
        }
        if (IsGiven(params, "job") && !GetParamString(params, "job")) {
            return std::unexpected(InvalidParams("'job' must be a string"));
        }
        const String job = IsGiven(params, "job") ? *GetParamString(params, "job") : String();
        const ArtGenSet* known = FindSet(*set);
        const int32_t pendingBefore = known != nullptr ? CountJobs(*known, ArtGenSetJobState::Pending) : 0;
        if (RetryJobs(*set, StringView(job)) == ArtGenSetEdit::NoSet) {
            return std::unexpected(MakeError(kNoSetCode, job.empty() ? Format("no set named '{}'", *set) : Format("no job '{}' in a set named '{}'", job, *set)));
        }
        ArtGenRetryAnswer reply;
        reply.set = *set;
        reply.retried = CountJobs(*known, ArtGenSetJobState::Pending) - pendingBefore;
        reply.unsaved = UnsavedOf(*set);
        return reply;
    }

    std::expected<ArtGenCancelAnswer, ControlError> ArtGenSession::CancelFromParams(JsonView params) {
        if (IsGiven(params, "job") && !GetParamString(params, "job")) {
            return std::unexpected(InvalidParams("'job' must be a string"));
        }
        if (IsGiven(params, "set") && !GetParamString(params, "set")) {
            return std::unexpected(InvalidParams("'set' must be a string"));
        }
        if (IsGiven(params, "all") && !GetParamBool(params, "all")) {
            return std::unexpected(InvalidParams("'all' must be a boolean"));
        }
        const bool all = GetParamBool(params, "all").value_or(false);
        const Optional<String> job = IsGiven(params, "job") ? GetParamString(params, "job") : Optional<String>();
        Optional<String> setName = IsGiven(params, "set") ? GetParamString(params, "set") : Optional<String>();

        if (job) {
            if (all) {
                return std::unexpected(InvalidParams("'job' and 'all' cannot be combined"));
            }
            if (!setName) {
                // The set of a job named alone: the one that has such a job to cancel
                for (const ArtGenSet& candidate : _sets) {
                    const auto found = std::find_if(candidate.jobs.begin(), candidate.jobs.end(), [&](const ArtGenSetJob& other) {
                        return other.name == *job && (other.state == ArtGenSetJobState::Pending || other.state == ArtGenSetJobState::Running);
                    });
                    if (found == candidate.jobs.end()) {
                        continue;
                    }
                    if (setName) {
                        return std::unexpected(InvalidParams(Format("several sets have a job '{}' in work; name the set", *job)));
                    }
                    setName = candidate.name;
                }
                if (!setName) {
                    return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' is in work in any set", *job)));
                }
            }
            if (CancelJob(*setName, *job) == ArtGenSetEdit::NoSet) {
                return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' in a set named '{}'", *job, *setName)));
            }
            ArtGenCancelAnswer reply;
            reply.job = *job;
            reply.set = *setName;
            reply.state = String(EnumUtils<ArtGenSetJobState>::ToString(FindJob(*MutableSet(*setName), *job)->state));
            reply.unsaved = UnsavedOf(*setName);
            return reply;
        }
        if (setName && all) {
            if (CancelSet(*setName) == ArtGenSetEdit::NoSet) {
                return std::unexpected(MakeError(kNoSetCode, Format("no set named '{}'", *setName)));
            }
            ArtGenCancelAnswer reply;
            reply.set = *setName;
            reply.state = String(StateNameOf(*FindSet(*setName)));
            reply.unsaved = UnsavedOf(*setName);
            return reply;
        }
        return std::unexpected(InvalidParams("cancel a job with 'job' (and 'set' when two sets have it), or a whole set with 'set' and 'all': true"));
    }

    std::expected<ArtGenAcceptSetAnswer, ControlError> ArtGenSession::AcceptSet(StringView setName) {
        ArtGenSet* set = MutableSet(setName);
        if (set == nullptr) {
            return std::unexpected(MakeError(kNoSetCode, Format("no set named '{}'", setName)));
        }
        if (IsActive(*set)) {
            return std::unexpected(MakeError(kBusyCode, Format("the set '{}' still has jobs to run; wait for it or cancel them", setName)));
        }

        // Nothing is written before every row is known to be ready; a kept row is final and a row another set accepted later holds the
        // game's file: both are left as they are
        Vector<const ArtGenSet*> newer;
        for (const ArtGenSetJob& job : set->jobs) {
            newer.push_back(FindNewerOwner(*set, job));
        }
        Vector<String> notPicked;
        Vector<String> failed;
        Vector<String> cancelled;
        for (size_t row = 0; row < set->jobs.size(); ++row) {
            const ArtGenSetJob& job = set->jobs[row];
            if ((job.accepted && job.accepted->kept) || newer[row] != nullptr) {
                continue;
            }
            if (job.state == ArtGenSetJobState::Failed) {
                failed.push_back(job.name);
            } else if (job.state == ArtGenSetJobState::Cancelled) {
                cancelled.push_back(job.name);
            } else if (!CandidateSeedOf(*set, job)) {
                notPicked.push_back(job.name);
            }
        }
        if (!notPicked.empty() || !failed.empty() || !cancelled.empty()) {
            String which;
            AppendNames(which, "not picked", notPicked);
            AppendNames(which, "failed", failed);
            AppendNames(which, "cancelled", cancelled);
            return std::unexpected(MakeError(kSetIncompleteCode, Format("the set '{}' is not ready to accept: {}", setName, which)));
        }
        // Only pictures have a frame, an atlas and a library file
        const bool image = StringView(set->kind) == kKindImage;
        const Path root = RootPath(_appRoot);
        struct Planned {
            size_t row = 0;
            int64_t seed = 0;
            ArtGenVariant variant;
        };
        Vector<Planned> planned;
        for (size_t row = 0; row < set->jobs.size(); ++row) {
            const ArtGenSetJob& job = set->jobs[row];
            if ((job.accepted && job.accepted->kept) || newer[row] != nullptr) {
                continue;
            }
            if (planned.empty() && !CanWriteKind(StringView(set->kind))) {
                return std::unexpected(MakeError(kAcceptFailedCode, String("accepting is not available here")));
            }
            if (!IsValidSpriteName(job.name)) {
                return std::unexpected(MakeError(kAcceptFailedCode, Format("the job name '{}' is not a valid sprite, clip or model name", job.name)));
            }
            const int64_t seed = *CandidateSeedOf(*set, job);
            auto variant = VariantToWrite(root, *set, job, seed);
            if (!variant) {
                return std::unexpected(MakeError(kAcceptFailedCode, Format("the job '{}': {}", job.name, variant.error())));
            }
            planned.push_back(Planned{row, seed, std::move(*variant)});
        }

        // The frame comes after the cheap checks: it decodes every variant of the set. A refusal changes nothing
        Optional<ArtGenSetProcessing> processing = set->processing;
        if (image && !planned.empty()) {
            auto measured = ProcessingOfSet(*set, root);
            if (!measured) {
                return std::unexpected(MakeError(kAcceptFailedCode, Format("the set '{}': the frame of its pictures cannot be made: {}", setName, measured.error())));
            }
            processing = std::move(*measured);
        }
        // The rows join the group loose and the group is packed once after the last one; with no packer each row packs by itself
        const bool deferPack = image && !set->atlas.empty() && _atlasPacker != nullptr;
        const ArtGenImagePlan imagePlan = PlanOf(processing, image ? set->atlas : String(), deferPack);

        // A failure halfway leaves the rows done accepted; the call can be made again, an accept replaces the same name. With the batch hooks
        // the library is saved once after the last file and the rows are marked only then, so a rolled-back library entry is never marked
        const bool batched = image && !planned.empty() && _batchBegin != nullptr && _batchEnd != nullptr;
        struct Written {
            ArtGenSetJob* job = nullptr;
            int64_t seed = 0;
        };
        Vector<Written> written;
        auto markRow = [&](ArtGenSetJob& job, int64_t seed) {
            job.pick = seed;
            NoteInboxPick(StringView(set->name), StringView(job.name), seed);
            job.accepted = ArtGenSetAccepted{job.name, NewAcceptDate(*set, job.name), false};
            // The frame is kept with the first row written, so a refusal or a failed first row leaves the set as it was
            if (image && !set->processing) {
                set->processing = processing;
            }
        };
        Vector<ArtGenAcceptedRow> accepted;
        Vector<String> done;
        Optional<String> rowFailure;
        size_t next = 0;
        if (batched) {
            _batchBegin();
        }
        for (size_t row = 0; row < set->jobs.size(); ++row) {
            ArtGenSetJob& job = set->jobs[row];
            ArtGenAcceptedRow item;
            item.job = job.name;
            if (next >= planned.size() || planned[next].row != row) {
                if (job.accepted && job.accepted->kept) {
                    item.kept = true;
                } else {
                    item.replacedBy = newer[row]->name;
                }
                accepted.push_back(std::move(item));
                continue;
            }
            Planned& plan = planned[next++];
            auto answer = WriteRow(plan.variant, StringView(job.name), imagePlan);
            if (!answer) {
                String doneNames;
                AppendNames(doneNames, "accepted before it", done);
                rowFailure = Format("the job '{}' (row {} of {}): {}; {}", job.name, row + 1, set->jobs.size(), answer.error().message, done.empty() ? String("accepted before it: none") : doneNames);
                if (deferPack && !done.empty()) {
                    *rowFailure += Format("; the atlas '{}' is not packed, call artgen_accept_set again to finish it", set->atlas);
                }
                break;
            }
            done.push_back(job.name);
            if (batched) {
                written.push_back(Written{&job, plan.seed});
            } else {
                markRow(job, plan.seed);
                SaveSet(*set);
                ++_version;
            }
            static_cast<ArtGenAcceptAnswer&>(item) = std::move(*answer);
            item.as = job.name;
            item.seed = plan.seed;
            item.alternatives = AlternativesBesides(job, plan.seed);
            accepted.push_back(std::move(item));
        }
        // The group is packed once, after the last row and inside the batch: the pack goes through the batch's save too, so the one write
        // of TextureLibrary.xml is EndAcceptBatch's. A failed row packs nothing (the rows done are in the group, loose)
        Optional<ArtGenAtlasAnswer> atlasReply;
        Optional<String> packFailure;
        if (!rowFailure && deferPack && !done.empty()) {
            auto packed = _atlasPacker(set->atlas);
            if (packed) {
                atlasReply = std::move(*packed);
            } else {
                packFailure = packed.error().message;
            }
        }
        Optional<String> saveFailure;
        if (batched) {
            auto ended = _batchEnd();
            if (ended) {
                for (const Written& row : written) {
                    markRow(*row.job, row.seed);
                }
                if (!written.empty()) {
                    SaveSet(*set);
                    ++_version;
                }
            } else {
                saveFailure = ended.error().message;
            }
        }
        if (saveFailure) {
            String doneNames;
            AppendNames(doneNames, "files written", done);
            String notMarked = Format("the library was not saved ({}), so no row of the set is marked; call again to finish: an accept replaces the same name", *saveFailure);
            if (packFailure) {
                notMarked += Format("; the atlas '{}' could not be packed either: {}", set->atlas, *packFailure);
            }
            if (rowFailure) {
                return std::unexpected(MakeError(kAcceptFailedCode, Format("{}; {}", *rowFailure, notMarked)));
            }
            return std::unexpected(MakeError(kAcceptFailedCode, Format("the set '{}': {}; {}", setName, doneNames, notMarked)));
        }
        if (rowFailure) {
            return std::unexpected(MakeError(kAcceptFailedCode, *rowFailure));
        }
        if (packFailure) {
            return std::unexpected(MakeError(kAcceptFailedCode, Format("the set '{}': its {} rows are accepted and in the app, but the atlas '{}' is not packed: {}; call artgen_accept_set again or "
                                                                       "press Pack under TextureLibrary.xml in Files to finish it",
                                                                       setName, done.size(), set->atlas, *packFailure)));
        }
        ArtGenAcceptSetAnswer reply;
        reply.set = set->name;
        reply.accepted = std::move(accepted);
        reply.atlas = std::move(atlasReply);
        reply.unsaved = UnsavedOf(StringView(set->name));
        return reply;
    }

    std::expected<ArtGenKeepAnswer, ControlError> ArtGenSession::KeepSet(StringView setName, StringView jobName) {
        ArtGenSet* set = MutableSet(setName);
        if (set == nullptr) {
            return std::unexpected(MakeError(kNoSetCode, Format("no set named '{}'", setName)));
        }
        // A more-run still to come would append variants to a row that was just made final
        if (IsActive(*set)) {
            return std::unexpected(MakeError(kBusyCode, Format("the set '{}' still has jobs to run; wait for it or cancel them", setName)));
        }
        if (!jobName.empty() && FindJob(*set, jobName) == nullptr) {
            return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' in a set named '{}'", jobName, setName)));
        }
        Vector<ArtGenSetJob*> rows;
        Vector<ArtGenKeepReplacedAnswer> replaced;
        Vector<String> replacedNames;
        for (ArtGenSetJob& job : set->jobs) {
            if (!IsLive(job) || (!jobName.empty() && StringView(job.name) != jobName)) {
                continue;
            }
            // The game's file is another set's variant now: keeping this row would record a seed the game does not hold
            if (const ArtGenSet* newer = FindNewerOwner(*set, job)) {
                if (!jobName.empty()) {
                    return std::unexpected(InvalidParams(Format("the job '{}' is replaced: the set '{}' accepted '{}' later; keep it there", job.name, newer->name, job.accepted->as)));
                }
                ArtGenKeepReplacedAnswer item;
                item.job = job.name;
                item.by = newer->name;
                replaced.push_back(std::move(item));
                replacedNames.push_back(Format("{} (by {})", job.name, newer->name));
                continue;
            }
            rows.push_back(&job);
        }
        if (rows.empty()) {
            String reason = jobName.empty() ? Format("the set '{}' has no live row to keep", setName) : Format("the job '{}' is not live: only an accepted row that is not kept can be kept", jobName);
            AppendNames(reason, "replaced by a newer set", replacedNames);
            return std::unexpected(InvalidParams(reason));
        }
        for (const ArtGenSetJob* job : rows) {
            if (!job->pick || BECore::FindVariant(*job, *job->pick) == nullptr) {
                return std::unexpected(MakeError(kAcceptFailedCode, Format("the job '{}' has no pick to keep", job->name)));
            }
        }
        if (_keeper == nullptr) {
            return std::unexpected(MakeError(kAcceptFailedCode, String("keeping is not available here")));
        }

        // The rows kept stay kept when a later one fails: the call can be made again for the rest
        Vector<String> kept;
        const auto failRow = [&kept](const ArtGenSetJob& job, const String& reason) {
            String doneNames;
            AppendNames(doneNames, "kept before it", kept);
            return std::unexpected(MakeError(kAcceptFailedCode, Format("the job '{}': {}; {}", job.name, reason, kept.empty() ? String("kept before it: none") : doneNames)));
        };
        for (ArtGenSetJob* job : rows) {
            // A single accept or a drop writes the app's file and no manifest, so the row's pick may not be what the app holds
            if (IsAnotherFileInApp(*set, *job)) {
                return failRow(*job, Format("the app's '{}' is another file now; pick a variant of the row again", job->accepted->as));
            }
            const String date = ArtGenTimestamp(std::chrono::system_clock::now());
            if (auto written = _keeper(StringView(set->kind), StringView(job->accepted->as), *job->pick, StringView(date)); !written) {
                return failRow(*job, written.error().message);
            }
            BECore::KeepJob(*job, StringView(date));
            kept.push_back(job->name);
            SaveSet(*set);
            ++_version;
        }
        ArtGenKeepAnswer reply;
        reply.set = set->name;
        reply.kept = std::move(kept);
        if (!replaced.empty()) {
            reply.replaced = std::move(replaced);
        }
        reply.unsaved = UnsavedOf(StringView(set->name));
        return reply;
    }

    std::expected<ArtGenKeepAnswer, ControlError> ArtGenSession::HandleKeep(JsonView params) {
        const auto set = GetParamString(params, "set");
        if (!set) {
            return std::unexpected(InvalidParams("'set' (string) is required"));
        }
        if (IsGiven(params, "job") && !GetParamString(params, "job")) {
            return std::unexpected(InvalidParams("'job' must be a string"));
        }
        const String job = IsGiven(params, "job") ? *GetParamString(params, "job") : String();
        auto answer = KeepSet(*set, StringView(job));
        if (!answer) {
            AppendUnsaved(answer.error(), *set);
        }
        return answer;
    }

    std::expected<ArtGenMoreAnswer, ControlError> ArtGenSession::HandleMore(JsonView params) {
        const auto set = GetParamString(params, "set");
        if (!set) {
            return std::unexpected(InvalidParams("'set' (string) is required"));
        }
        int32_t count = 1;
        if (IsGiven(params, "count")) {
            const auto given = GetParamInt(params, "count");
            if (!given) {
                return std::unexpected(InvalidParams("'count' must be an integer"));
            }
            // Out of the range of int32_t is out of the allowed range too: MoreVariants says so
            count = *given > kArtGenSetMaxCount || *given < 0 ? 0 : static_cast<int32_t>(*given);
        }
        Optional<int64_t> seed;
        if (IsGiven(params, "seed")) {
            seed = GetParamInt(params, "seed");
            if (!seed) {
                return std::unexpected(InvalidParams("'seed' must be an integer"));
            }
        }
        Vector<String> jobs;
        if (IsGiven(params, "jobs")) {
            const JsonView list = *FindParam(params, "jobs");
            if (!list.IsArray()) {
                return std::unexpected(InvalidParams("'jobs' must be a list of job names"));
            }
            for (const JsonView item : list.Items()) {
                const Optional<String> name = AsString(item);
                if (!name) {
                    return std::unexpected(InvalidParams("'jobs' must be a list of job names"));
                }
                jobs.push_back(*name);
            }
            if (jobs.empty()) {
                return std::unexpected(InvalidParams("'jobs' is empty: name the rows or leave it out"));
            }
        }
        return MoreVariants(*set, count, seed, jobs);
    }

    std::expected<ArtGenAcceptSetAnswer, ControlError> ArtGenSession::HandleAcceptSet(JsonView params) {
        const auto set = GetParamString(params, "set");
        if (!set) {
            return std::unexpected(InvalidParams("'set' (string) is required"));
        }
        auto answer = AcceptSet(*set);
        if (!answer) {
            AppendUnsaved(answer.error(), *set);
        }
        return answer;
    }

    Vector<ArtGenSetSummaryAnswer> ArtGenSession::BuildSetSummaries() const {
        Vector<ArtGenSetSummaryAnswer> sets;
        for (const ArtGenSet& set : _sets) {
            ArtGenSetSummaryAnswer item;
            item.jobs.pending = CountJobs(set, ArtGenSetJobState::Pending);
            item.jobs.running = CountJobs(set, ArtGenSetJobState::Running);
            item.jobs.done = CountJobs(set, ArtGenSetJobState::Done);
            item.jobs.failed = CountJobs(set, ArtGenSetJobState::Failed);
            item.jobs.cancelled = CountJobs(set, ArtGenSetJobState::Cancelled);
            item.name = set.name;
            item.preset = set.preset;
            item.kind = set.kind;
            item.count = set.count;
            item.seed = set.seed;
            item.state = String(StateNameOf(set));
            item.picked = PickedCount(set);
            item.accepted = AcceptedCount(set);
            item.live = CountLive(set);
            item.kept = CountKept(set);
            if (set.reference) {
                item.reference = MakeArtGenReferenceAnswer(*set.reference);
            }
            if (!set.atlas.empty()) {
                item.atlas = set.atlas;
            }
            if (set.target == ArtGenTarget::Gpu) {
                item.target = String(kArtGenGpuProvider);
            }
            if (!set.unsaved.empty()) {
                item.unsaved = set.unsaved;
            }
            sets.push_back(std::move(item));
        }
        return sets;
    }

}  // namespace BECore
