#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuRun.h>
#include <Widgets/ArtGen/Inbox/ArtInboxControl.h>
#include <Widgets/ArtGen/Sets/ArtGenSetStore.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        constexpr StringView kStateActive = "Active";
        constexpr StringView kStateComplete = "Complete";

        /// What `artgen_set` and `artgen_state` call a set: Active while a job is Pending or Running, else Complete
        StringView StateNameOf(const ArtGenSet& set) {
            return IsActive(set) ? kStateActive : kStateComplete;
        }

        int32_t AcceptedCount(const ArtGenSet& set) {
            return static_cast<int32_t>(std::count_if(set.jobs.begin(), set.jobs.end(), [](const ArtGenSetJob& job) { return job.accepted.has_value(); }));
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

        ArtGenCostAnswer MakeCostAnswer(const ArtGenRunCost& cost) {
            ArtGenCostAnswer answer;
            if (cost.estimate) {
                answer.count = cost.estimate->count;
                answer.maxExtra = cost.estimate->maxExtra;
                answer.perImage = cost.estimate->perImage;
                answer.total = cost.estimate->total;
            }
            answer.spent = cost.spent;
            if (!cost.budgetNote.empty()) {
                answer.budgetNote = cost.budgetNote;
            }
            return answer;
        }

        /// An error has no `unsaved` member: a call that failed halfway says it in the message
        void AppendUnsaved(const ArtGenSession& session, ControlError& error, StringView name) {
            if (const Optional<String> unsaved = session.UnsavedOf(name)) {
                error.message = Format("{}; manifest.json is not written: {}", error.message, *unsaved);
            }
        }

        std::expected<ArtGenSetupQueuedAnswer, ControlError> HandleSetup(ArtGenSession& session, JsonView params) {
            const auto name = GetParamString(params, "action");
            if (!name) {
                return std::unexpected(InvalidParams("'action' must be a string"));
            }
            if (*name == "cancel") {
                if (!session.IsSetupBusy()) {
                    return std::unexpected(ControlError{String(kNoSetupCode), String("no setup action in work")});
                }
                session.CancelSetup();
                return ArtGenSetupQueuedAnswer{};
            }
            const auto action = EnumUtils<ArtGenSetupAction>::Cast(StringView(name->data(), name->size()));
            if (!action || *action == ArtGenSetupAction::None) {
                return std::unexpected(InvalidParams("'action' must be Plan, Install, Start, Stop or cancel"));
            }
            auto id = session.RequestSetup(*action);
            if (!id) {
                return std::unexpected(ControlError{String(kBusyCode), id.error()});
            }
            ArtGenSetupQueuedAnswer reply;
            reply.id = *id;
            reply.serviceConnected = session.IsServiceConnected();
            return reply;
        }

        std::expected<ArtGenSavedAnswer, ControlError> HandleSavePreset(ArtGenSession& session, JsonView params) {
            const auto name = GetParamString(params, "name");
            const Optional<JsonView> preset = FindParam(params, "preset");
            if (!name || !preset) {
                return std::unexpected(InvalidParams("'name' (string) and 'preset' (object) are required"));
            }
            auto saved = session.SavePreset(*name, SortedTextOf(*preset));
            if (!saved) {
                return std::unexpected(InvalidParams(saved.error()));
            }
            ArtGenSavedAnswer reply;
            reply.path = *saved;
            return reply;
        }

        /// `artgen_cancel` with `job` or `set`: the one job, or the whole set
        std::expected<ArtGenCancelAnswer, ControlError> CancelFromParams(ArtGenSession& session, JsonView params) {
            const std::expected<Optional<String>, ControlError> readJob = ReadOptionalParam<String>(params, "job");
            if (!readJob) {
                return std::unexpected(readJob.error());
            }
            std::expected<Optional<String>, ControlError> readSet = ReadOptionalParam<String>(params, "set");
            if (!readSet) {
                return std::unexpected(readSet.error());
            }
            const std::expected<Optional<bool>, ControlError> readAll = ReadOptionalParam<bool>(params, "all");
            if (!readAll) {
                return std::unexpected(readAll.error());
            }
            const bool all = readAll->value_or(false);
            const Optional<String>& job = *readJob;
            Optional<String> setName = std::move(*readSet);

            if (job) {
                if (all) {
                    return std::unexpected(InvalidParams("'job' and 'all' cannot be combined"));
                }
                if (!setName) {
                    // The set of a job named alone: the one that has such a job to cancel
                    for (const ArtGenSet& candidate : session.GetSets()) {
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
                if (session.CancelJob(*setName, *job) == ArtGenSetEdit::NoSet) {
                    return std::unexpected(MakeError(kNoSetCode, Format("no job '{}' in a set named '{}'", *job, *setName)));
                }
                ArtGenCancelAnswer reply;
                reply.job = *job;
                reply.set = *setName;
                reply.state = String(EnumUtils<ArtGenSetJobState>::ToString(FindJob(*session.FindSet(*setName), *job)->state));
                reply.unsaved = session.UnsavedOf(*setName);
                return reply;
            }
            if (setName && all) {
                if (session.CancelSet(*setName) == ArtGenSetEdit::NoSet) {
                    return std::unexpected(MakeError(kNoSetCode, Format("no set named '{}'", *setName)));
                }
                ArtGenCancelAnswer reply;
                reply.set = *setName;
                reply.state = String(StateNameOf(*session.FindSet(*setName)));
                reply.unsaved = session.UnsavedOf(*setName);
                return reply;
            }
            return std::unexpected(InvalidParams("cancel a job with 'job' (and 'set' when two sets have it), or a whole set with 'set' and 'all': true"));
        }

        std::expected<ArtGenCancelAnswer, ControlError> HandleCancel(ArtGenSession& session, JsonView params) {
            if (IsGiven(params, "job") || IsGiven(params, "set") || IsGiven(params, "all")) {
                return CancelFromParams(session, params);
            }
            if (!session.IsRunInWork()) {
                return std::unexpected(MakeError(kNoRunCode, String("no run in work")));
            }
            session.Cancel();
            return ArtGenCancelAnswer{};
        }

        std::expected<ArtGenRetryAnswer, ControlError> HandleRetry(ArtGenSession& session, JsonView params) {
            const auto set = GetParamString(params, "set");
            if (!set) {
                return std::unexpected(InvalidParams("'set' (string) is required"));
            }
            const std::expected<Optional<String>, ControlError> readJob = ReadOptionalParam<String>(params, "job");
            if (!readJob) {
                return std::unexpected(readJob.error());
            }
            const String job = readJob->value_or(String());
            const ArtGenSet* known = session.FindSet(*set);
            const int32_t pendingBefore = known != nullptr ? CountJobs(*known, ArtGenSetJobState::Pending) : 0;
            if (session.RetryJobs(*set, StringView(job)) == ArtGenSetEdit::NoSet) {
                return std::unexpected(MakeError(kNoSetCode, job.empty() ? Format("no set named '{}'", *set) : Format("no job '{}' in a set named '{}'", job, *set)));
            }
            ArtGenRetryAnswer reply;
            reply.set = *set;
            reply.retried = CountJobs(*known, ArtGenSetJobState::Pending) - pendingBefore;
            reply.unsaved = session.UnsavedOf(*set);
            return reply;
        }

        std::expected<ArtGenKeepAnswer, ControlError> HandleKeep(ArtGenSession& session, JsonView params) {
            const auto set = GetParamString(params, "set");
            if (!set) {
                return std::unexpected(InvalidParams("'set' (string) is required"));
            }
            const std::expected<Optional<String>, ControlError> readJob = ReadOptionalParam<String>(params, "job");
            if (!readJob) {
                return std::unexpected(readJob.error());
            }
            const String job = readJob->value_or(String());
            auto answer = session.KeepSet(*set, StringView(job));
            if (!answer) {
                AppendUnsaved(session, answer.error(), *set);
            }
            return answer;
        }

        std::expected<ArtGenMoreAnswer, ControlError> HandleMore(ArtGenSession& session, JsonView params) {
            const auto set = GetParamString(params, "set");
            if (!set) {
                return std::unexpected(InvalidParams("'set' (string) is required"));
            }
            int32_t count = 1;
            const std::expected<Optional<int64_t>, ControlError> readCount = ReadOptionalParam<int64_t>(params, "count");
            if (!readCount) {
                return std::unexpected(readCount.error());
            }
            if (const Optional<int64_t>& given = *readCount) {
                // Out of the range of int32_t is out of the allowed range too: MoreVariants says so
                count = *given > kArtGenSetMaxCount || *given < 0 ? 0 : static_cast<int32_t>(*given);
            }
            const std::expected<Optional<int64_t>, ControlError> seed = ReadOptionalParam<int64_t>(params, "seed");
            if (!seed) {
                return std::unexpected(seed.error());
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
            return session.MoreVariants(*set, count, *seed, jobs);
        }

        std::expected<ArtGenAcceptSetAnswer, ControlError> HandleAcceptSet(ArtGenSession& session, JsonView params) {
            const auto set = GetParamString(params, "set");
            if (!set) {
                return std::unexpected(InvalidParams("'set' (string) is required"));
            }
            auto answer = session.AcceptSet(*set);
            if (!answer) {
                AppendUnsaved(session, answer.error(), *set);
            }
            return answer;
        }

        Vector<ArtGenSetSummaryAnswer> BuildSetSummaries(const ArtGenSession& session) {
            Vector<ArtGenSetSummaryAnswer> sets;
            for (const ArtGenSet& set : session.GetSets()) {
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

        ArtGenStateAnswer BuildState(const ArtGenSession& session) {
            const ArtGenServiceStatus& status = session.GetServiceStatus();
            const ArtGenRun& lastRun = session.GetRun();
            const ArtGenSetup& lastSetup = session.GetSetup();
            ArtGenStateAnswer state;
            ArtGenServiceAnswer& service = state.service;
            service.connected = session.IsServiceConnected();
            service.polls = session.PollCount();
            service.state = status.state;
            service.reason = status.reason;
            service.generator = status.generator;
            service.startedHere = status.startedHere;
            for (const auto& preset : status.presets) {
                ArtGenPresetRowAnswer row;
                row.name = preset.name;
                row.title = preset.title;
                row.source = preset.source;
                row.kind = preset.kind;
                row.provider = preset.provider;
                if (preset.price) {
                    row.price.emplace().perImage = *preset.price;
                }
                if (!preset.error.empty()) {
                    row.error = preset.error;
                }
                service.presets.push_back(std::move(row));
            }
            for (const auto& provider : status.providers) {
                service.providers.push_back(MakeArtGenProviderAnswer(provider));
            }
            for (const auto& workflow : status.workflows) {
                ArtGenWorkflowRowAnswer row;
                row.name = workflow.name;
                row.source = workflow.source;
                row.kind = workflow.kind;
                if (!workflow.error.empty()) {
                    row.error = workflow.error;
                }
                service.workflows.push_back(std::move(row));
            }

            ArtGenRunAnswer& run = state.run;
            run.id = lastRun.id;
            run.state = String(EnumUtils<ArtGenRunState>::ToString(lastRun.state));
            run.preset = lastRun.preset;
            run.draft = !lastRun.presetData.empty();
            run.subject = lastRun.subject;
            run.count = lastRun.count;
            run.seed = lastRun.seed;
            if (lastRun.reference) {
                run.reference = MakeArtGenReferenceAnswer(*lastRun.reference);
            }
            run.image = lastRun.image;
            run.maxCost = lastRun.maxCost;
            if (lastRun.cost) {
                run.cost = MakeCostAnswer(*lastRun.cost);
            }
            run.step = lastRun.step;
            run.steps = lastRun.steps;
            run.error = lastRun.error;
            run.cancelRequested = lastRun.cancelRequested;
            if (lastRun.target == ArtGenTarget::Gpu) {
                run.target = String(kArtGenGpuProvider);
                run.ahead = lastRun.ahead;
                run.percent = lastRun.percent;
                if (!lastRun.note.empty()) {
                    run.note = lastRun.note;
                }
            }
            for (const auto& variant : lastRun.variants) {
                ArtGenVariantAnswer item;
                item.seed = variant.seed;
                item.path = variant.path;
                item.provenance = variant.provenancePath;
                item.kind = variant.kind;
                run.variants.push_back(std::move(item));
            }

            ArtGenSetupAnswer& setup = state.setup;
            setup.id = lastSetup.id;
            setup.action = String(EnumUtils<ArtGenSetupAction>::ToString(lastSetup.action));
            setup.state = String(EnumUtils<ArtGenSetupState>::ToString(lastSetup.state));
            setup.platform = lastSetup.platform;
            setup.root = lastSetup.root;
            setup.downloadBytes = lastSetup.downloadBytes;
            for (const auto& step : lastSetup.plan) {
                ArtGenSetupStepAnswer item;
                item.what = step.what;
                item.state = step.state;
                item.size = step.size;
                item.licence = step.licence;
                setup.plan.push_back(std::move(item));
            }
            setup.current = lastSetup.current;
            setup.done = lastSetup.done;
            setup.total = lastSetup.total;
            setup.log = lastSetup.log;
            setup.error = lastSetup.error;
            setup.cancelRequested = lastSetup.cancelRequested;

            state.sets = BuildSetSummaries(session);
            state.appRoot = session.GetAppRoot();
            if (const ArtGenGpuRun* gpu = session.GetGpuRun()) {
                gpu->AddState(state);
                state.target = String(session.GetTarget() == ArtGenTarget::Gpu ? kArtGenGpuProvider : kArtGenDefaultProvider);
            }
            return state;
        }

    }  // namespace

    std::expected<ArtGenQueuedAnswer, ControlError> ArtGenSession::HandleGenerate(JsonView params) {
        const Optional<JsonView> presetJson = FindParam(params, "preset");
        const auto preset = GetParamString(params, "preset");
        const auto subject = GetParamString(params, "subject");
        const bool draft = presetJson && presetJson->IsObject();
        Optional<ArtGenReference> reference;
        if (IsGiven(params, "reference")) {
            auto read = ReadArtGenReference(*FindParam(params, "reference"));
            if (!read) {
                return std::unexpected(InvalidParams(read.error()));
            }
            reference = std::move(*read);
        }
        const bool fromPicture = reference && StringView(reference->mode) == kArtGenReferenceSourceMode;
        if ((!preset && !draft) || (!subject && (!fromPicture || IsGiven(params, "subject")))) {
            return std::unexpected(InvalidParams("'preset' must be a name or a preset object and 'subject' a string"));
        }
        const auto count = FindParam(params, "count") ? GetParamInt(params, "count") : Optional<int64_t>(4);
        if (!count) {
            return std::unexpected(InvalidParams("'count' must be an integer"));
        }
        const std::expected<Optional<int64_t>, ControlError> readSeed = ReadOptionalParam<int64_t>(params, "seed");
        if (!readSeed) {
            return std::unexpected(readSeed.error());
        }
        const Optional<int64_t> seed = *readSeed;
        Optional<double> maxCost;
        if (IsGiven(params, "maxCost")) {
            maxCost = ArtGenAmountOf(params, "maxCost");
            if (!maxCost) {
                return std::unexpected(InvalidParams("'maxCost' must be a number of USD, 0 or more"));
            }
        }
        const auto target = ReadTargetParam(params);
        if (!target) {
            return std::unexpected(InvalidParams(target.error()));
        }
        const int32_t clamped = *count > kMaxCount || *count < 0 ? 0 : static_cast<int32_t>(*count);
        auto id = draft ? RequestDraft(GetParamString(params, "presetName").value_or(String()), SortedTextOf(*presetJson), subject.value_or(String()), clamped, seed, false, std::move(reference),
                                       maxCost, *target)
                        : Request(*preset, subject.value_or(String()), clamped, seed, false, std::move(reference), maxCost, *target);
        if (!id) {
            const StringView code = IsBusy() ? kBusyCode : ControlErrors::kInvalidParams;
            return std::unexpected(ControlError{String(code), id.error()});
        }
        ArtGenQueuedAnswer reply;
        reply.id = *id;
        reply.serviceConnected = IsServiceConnected();
        return reply;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::HandleAccept(JsonView params) {
        const auto seed = GetParamInt(params, "seed");
        if (!seed) {
            return std::unexpected(InvalidParams("'seed' (integer) is required"));
        }
        const Optional<JsonView> use = FindParam(params, "useOnSelected");
        if (use && !use->IsBool()) {
            return std::unexpected(InvalidParams("'useOnSelected' must be a boolean"));
        }
        const bool useOnSelected = use && use->AsBool().value_or(false);
        // Of an inbox order the variant and its preset come from its files; without one, from the current run
        Optional<ArtInboxFound> source;
        String order;
        if (IsGiven(params, "order")) {
            order = StringOr(params, "order");
            auto found = FindInboxVariant(StringView(order), *seed);
            if (!found) {
                return std::unexpected(found.error());
            }
            source = std::move(*found);
        }
        const ArtGenVariant* variant = source ? &source->variant : FindVariant(*seed);
        ArtInboxAcceptRequest request;
        request.useOnSelected = useOnSelected;
        const auto accept = [&](auto&& ofRun) -> std::expected<ArtGenAcceptAnswer, ControlError> { return source ? AcceptInboxVariant(StringView(order), *seed, request) : ofRun(); };
        if (variant != nullptr && variant->IsModel()) {
            if (IsGiven(params, "sprite") || IsGiven(params, "clip")) {
                return std::unexpected(MakeError(kAcceptFailedCode, String("a model is accepted by name, not as a sprite or a clip")));
            }
            const auto name = GetParamString(params, "name");
            if (!name) {
                return std::unexpected(InvalidParams("'name' (string) is required for a model"));
            }
            request.name = *name;
            return accept([&] { return AcceptModel(*seed, *name, useOnSelected); });
        }
        if (variant != nullptr && variant->IsAudio()) {
            ArtGenSoundTarget target;
            target.name = GetParamString(params, "name").value_or(String());
            target.clip = GetParamString(params, "clip").value_or(String());
            const Optional<JsonView> soundJson = FindParam(params, "sound");
            auto settings = ReadArtGenSoundSettings(soundJson ? *soundJson : JsonView());
            if (!settings) {
                return std::unexpected(InvalidParams(settings.error()));
            }
            request.name = target.name;
            request.clip = target.clip;
            request.sound = *settings;
            return accept([&] { return AcceptSound(*seed, target, *settings, useOnSelected); });
        }
        const auto sprite = GetParamString(params, "sprite");
        if (!sprite) {
            return std::unexpected(InvalidParams("'sprite' (string) is required for an image"));
        }
        if (source && source->ofSet && (IsGiven(params, "image") || IsGiven(params, "atlas"))) {
            return std::unexpected(InvalidParams("a row of a set is cut by its set and joins the set's atlas: leave 'image' and 'atlas' out"));
        }
        ArtGenImageSettings settings = source ? ImageSettingsOf(StringView(source->presetData), {}) : ImageSettingsOfRun();
        if (const Optional<JsonView> image = FindParam(params, "image"); image && !image->IsNull()) {
            if (!image->IsObject()) {
                return std::unexpected(InvalidParams("'image' must be an object {trim, padding, maxSize}"));
            }
            // The call's keys over the preset's settings: the settings as a record (`JsonMemberMap`, keys in byte order) take each key of the call
            // as its value, then are read like any record, so a key the call leaves out keeps the preset's and a bad one names itself
            JsonMemberMap merged;
            String base;
            JsonWriter baseWriter(base);
            WriteArtGenImageSettings(baseWriter, settings);
            JsonTape baseTape;
            static_cast<void>(baseTape.Parse(base));
            merged.Assign(JsonView(baseTape, 0), {});
            for (const JsonMember member : image->Members()) {
                String key;
                member.key.ReadText(key);
                merged.Set(key, member.value.Raw());
            }
            String mergedText;
            JsonWriter mergedWriter(mergedText);
            merged.Write(mergedWriter);
            JsonTape mergedTape;
            static_cast<void>(mergedTape.Parse(mergedText));
            auto parsed = ReadArtGenImageSettings(JsonView(mergedTape, 0));
            if (!parsed) {
                return std::unexpected(InvalidParams(Format("'image': {}", parsed.error())));
            }
            settings = *parsed;
        }
        String atlas = source ? AtlasOf(StringView(source->presetData), {}) : AtlasOfRun();
        if (IsGiven(params, "atlas")) {
            const auto name = GetParamString(params, "atlas");
            if (!name || (!name->empty() && !IsValidSpriteName(StringView(*name)))) {
                return std::unexpected(InvalidParams(Format("'atlas' must be an atlas group name ({}) or \"\" for none", kSpriteNameRule)));
            }
            atlas = *name;
        }
        request.name = *sprite;
        request.image = settings;
        request.atlas = atlas;
        return accept([&] { return Accept(*seed, *sprite, useOnSelected, &settings, &atlas); });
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
        const std::expected<Optional<int64_t>, ControlError> readCount = ReadOptionalParam<int64_t>(params, "count");
        if (!readCount) {
            return std::unexpected(readCount.error());
        }
        if (const Optional<int64_t>& count = *readCount) {
            // Out of the range of int32_t is out of the allowed range too: EnqueueSet says so
            request.count = *count > kArtGenSetMaxCount || *count < 0 ? 0 : static_cast<int32_t>(*count);
        }
        const std::expected<Optional<int64_t>, ControlError> readSeed = ReadOptionalParam<int64_t>(params, "seed");
        if (!readSeed) {
            return std::unexpected(readSeed.error());
        }
        request.seed = *readSeed;
        if (IsGiven(params, "set")) {
            const auto name = GetParamString(params, "set");
            if (!name || name->empty()) {
                return std::unexpected(InvalidParams(Format("'set' must be a name of {}", kSpriteNameRule)));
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
                return std::unexpected(InvalidParams(Format("'atlas' must be an atlas group name ({}) or \"\" for none", kSpriteNameRule)));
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

    void ArtGenSession::RegisterControl(ControlService& service) {
        if (_registeredOn == &service) {
            return;
        }
        _registeredOn = &service;
        Register<&ArtGenSession::HandlePoll>(service, *this, "artgen_poll");
        Register<&ArtGenSession::HandleProgress>(service, *this, "artgen_progress");
        Register<&ArtGenSession::HandleImage>(service, *this, "artgen_image");
        Register<&ArtGenSession::HandleDone>(service, *this, "artgen_done");
        Register<&ArtGenSession::HandleSpendReport>(service, *this, "artgen_spend_report");
        Register<&ArtGenSession::HandleGenerate>(service, *this, "artgen_generate");
        Register<&HandleCancel>(service, *this, "artgen_cancel");
        Register<&ArtGenSession::HandleAccept>(service, *this, "artgen_accept");
        Register<&ArtGenSession::HandleSetupReport>(service, *this, "artgen_setup_report");
        Register<&HandleSetup>(service, *this, "artgen_setup");
        service.RegisterHandler("artgen_state", [this](ControlCall& call) { call.ReplyObject(BuildState(*this)); });
        RegisterSetControl(service);
        RegisterInboxControl(service);
        RegisterSourcesControl(service);

        service.DescribeMethod(
            "artgen_generate",
            ControlMethodInfo{
                "Asks the art generation service for images of a style preset of the app (the Generate panel's button)",
                {ControlParamInfo{"preset", "string|object", true, "a preset name (the app's, else the engine's starter), or a preset object (a draft)"},
                 ControlParamInfo{"presetName", "string", false, "with a draft: the name it is shown under"},
                 ControlParamInfo{"subject", "string", false,
                                  "what to draw; replaces {subject} in the preset's prompt. Required, except with a 'source' reference: then the picture's file "
                                  "name when missing"},
                 ControlParamInfo{"count", "integer", false, "images, 1 to 16 (default 4)"}, ControlParamInfo{"seed", "integer", false, "the first seed; image i takes seed + i (default random)"},
                 ControlParamInfo{"reference", "object", false,
                                  "a picture the images start from: {mode (init), image (a path relative to the app root, or absolute), weight (0 to 1, how "
                                  "strongly the picture holds; the mode's default when missing)}; replaces the preset's own reference. For a model preset: {mode "
                                  "(source), image}, the picture the model is made from, without a weight"},
                 ControlParamInfo{"maxCost", "number", false, "USD this run may spend on a paid provider at most; it can only lower the service's limit of a run"},
                 ControlParamInfo{"provider", "string", false,
                                  "where a comfyui preset runs: \"gpu\" (My GPU machine, signed in to in the panel) or \"comfyui\" (the generation service on this computer); "
                                  "missing takes the panel's choice"}}});
        service.DescribeMethod(
            "artgen_accept",
            ControlMethodInfo{
                "Makes an image of the current run a sprite of the app (trimmed to what is drawn and downscaled, a PNG into assets/artgen, "
                "TextureLibrary entry, reload), a sound a clip (processed, a WAV into assets/artgen or over a clip path of the app, reload), or a "
                "model a .glb of the app (checked by the engine, into assets/artgen, reload)",
                {ControlParamInfo{"seed", "integer", true, "the seed of the image, sound or model (artgen_state.run.variants)"},
                 ControlParamInfo{"order", "string", false, "an order of artgen_inbox the variant is of; missing: the current run"},
                 ControlParamInfo{"sprite", "string", false, "an image: the sprite name, 1 to 64 of A-Z a-z 0-9 _ -"},
                 ControlParamInfo{"image", "object", false,
                                  "an image: trim, padding (percent, 0 to 25), maxSize (pixels, 0 or 16 to 4096); a missing key keeps the preset's value (its accept key, else the "
                                  "defaults)"},
                 ControlParamInfo{"atlas", "string", false, "an image: the atlas group the sprite joins and packs into; \"\" for none; missing keeps the preset's atlas key (none when it has none)"},
                 ControlParamInfo{"name", "string", false, "a sound: the clip assets/artgen/<name>.wav; a model (required, 1 to 64 of A-Z a-z 0-9 _ -): assets/artgen/<name>.glb"},
                 ControlParamInfo{"clip", "string", false, "a sound: instead of name, the app's clip to replace (assets/.../x.wav)"},
                 ControlParamInfo{"sound", "object", false, "a sound: mono, trimDb, maxSeconds, sampleRate, fadeInMs, fadeOutMs, peakDb (null: off)"},
                 ControlParamInfo{"useOnSelected", "boolean", false, "also put it on the node selected in the scene editor"}}});
        service.DescribeMethod(
            "artgen_cancel",
            ControlMethodInfo{
                "Stops the run (of the art generation service or an order on My GPU machine; of a set the running job, the set goes on); the images made stay. With job or set, cancels that job, or "
                "every job of the set",
                {ControlParamInfo{"job", "string", false, "a job of a set: cancel it (a pending one at once, the running one through the service)"},
                 ControlParamInfo{"set", "string", false, "the set of the job (default: the only active set that has the job), or with all the set to cancel"},
                 ControlParamInfo{"all", "boolean", false, "with set: cancel every pending job and the running one"}}});
        service.DescribeMethod(
            "artgen_state", ControlMethodInfo{"The art generation service and My GPU machine as the editor sees them, the current run with its images, and a summary of each set", {}, /*quiet=*/true});
        service.DescribeMethod("artgen_setup", ControlMethodInfo{"Asks the art generation service to plan, install, start or stop its generator (the panel's Set up / Start / Stop)",
                                                                 {ControlParamInfo{"action", "string", true, "Plan, Install, Start, Stop, or cancel (an install in work)"}}});
        Register<&HandleSavePreset>(service, *this, "artgen_save_preset");
        service.DescribeMethod("artgen_save_preset", ControlMethodInfo{"Writes a style preset of the app (artgen/presets/<name>.json), as the panel's Save does",
                                                                       {ControlParamInfo{"name", "string", true, "1 to 64 of A-Z a-z 0-9 _ -"},
                                                                        ControlParamInfo{"preset", "object", true, "the preset (tools/artgen/CLAUDE.md, \"Presets\")"}}});
        service.DescribeMethod(
            "artgen_poll",
            ControlMethodInfo{"Called by the art generation service: its status in, the app root and a new request (with outDir and name for a job of a set) or a cancel out", {}, /*quiet=*/true});
        service.DescribeMethod("artgen_progress",
                               ControlMethodInfo{"Called by the art generation service: how far the image in work is; stale when the request is not the current one", {}, /*quiet=*/true});
        service.DescribeMethod("artgen_image", ControlMethodInfo{"Called by the art generation service: one finished image or sound of the request", {}, /*quiet=*/true});
        service.DescribeMethod("artgen_done", ControlMethodInfo{"Called by the art generation service: the request ended, with an error when it failed", {}, /*quiet=*/true});
        service.DescribeMethod("artgen_setup_report", ControlMethodInfo{"Called by the art generation service: the plan, the progress or the end of a setup action", {}, /*quiet=*/true});
        service.DescribeMethod("artgen_spend_report",
                               ControlMethodInfo{"Called by the art generation service: what a paid run may cost, why it left an extra file out and what it spent", {}, /*quiet=*/true});
    }

    void ArtGenSession::RegisterSetControl(ControlService& service) {
        Register<&ArtGenSession::HandleEnqueue>(service, *this, "artgen_enqueue");
        Register<&ArtGenSession::HandleSet>(service, *this, "artgen_set");
        Register<&ArtGenSession::HandlePick>(service, *this, "artgen_pick");
        Register<&HandleRetry>(service, *this, "artgen_retry");
        Register<&HandleAcceptSet>(service, *this, "artgen_accept_set");
        Register<&HandleKeep>(service, *this, "artgen_keep");
        Register<&HandleMore>(service, *this, "artgen_more");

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

}  // namespace BECore
