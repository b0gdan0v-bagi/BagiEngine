#include <BECore/File/File.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <chrono>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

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

    }  // namespace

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

}  // namespace BECore
