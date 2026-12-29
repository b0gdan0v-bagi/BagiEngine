#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuRun.h>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        /// A number of files a report may name
        Optional<int32_t> FileCountOf(JsonView params, StringView key) {
            const Optional<int64_t> count = GetParamInt(params, key);
            if (!count || *count < 0 || *count > std::numeric_limits<int32_t>::max()) {
                return {};
            }
            return static_cast<int32_t>(*count);
        }

    }  // namespace

    void ArtGenSession::EndLostActions(StringView instance, Optional<int64_t> heldRun, Optional<int64_t> heldSetup) {
        // Lost: its holder polls without it, or another service polls and the holder has been silent too long (two live ones end nothing)
        const auto isLost = [this, instance](ArtGenHolder& holder, uint32_t id, Optional<int64_t> held) {
            if (instance.empty() || holder.instance.empty()) {
                return false;
            }
            if (instance != StringView(holder.instance)) {
                return _lastPollSeconds - holder.seenSeconds > kServiceTimeoutSeconds;
            }
            holder.seenSeconds = _lastPollSeconds;
            return !held || *held != static_cast<int64_t>(id);
        };
        // Nothing is sent again: a paid call may have been made
        if (_run.state == ArtGenRunState::Running && _run.target == ArtGenTarget::Service && isLost(_run.holder, _run.id, heldRun)) {
            _run.state = ArtGenRunState::Failed;
            _run.error = ArtGenControl::kRunLostText;
            _run.step = 0;
            ++_version;
            EndSetJob({});
        }
        if (_setup.state == ArtGenSetupState::Running && isLost(_setup.holder, _setup.id, heldSetup)) {
            _setup.state = ArtGenSetupState::Failed;
            _setup.error = ArtGenControl::kSetupLostText;
            _setup.current.clear();
            ++_version;
        }
    }

    // By hand (ArtGenSession.h, `HandlePoll`): `request.preset` is a name or the text of an inline draft in the middle of the reply
    std::expected<String, ControlError> ArtGenSession::HandlePoll(JsonView params) {
        if (!params.IsObject()) {
            return std::unexpected(InvalidParams("params must be an object"));
        }
        ArtGenServiceStatus status;
        status.state = StringOr(params, "state", kGeneratorReady);
        status.reason = StringOr(params, "reason");
        status.generator = StringOr(params, "generator");
        status.startedHere = GetParamBool(params, "startedHere").value_or(false);
        const bool wasConnected = IsServiceConnected();
        const bool changed = status.state != _status.state || status.reason != _status.reason || status.generator != _status.generator || status.startedHere != _status.startedHere;
        status.presets = std::move(_status.presets);
        status.workflows = std::move(_status.workflows);
        status.providers = std::move(_status.providers);
        _status = std::move(status);
        ReadCatalog(params);
        ReadProviders(params);
        _lastPollSeconds = _clock();
        ++_pollCount;
        if (changed || !wasConnected) {
            ++_version;
        }

        // What the reply says is decided first and written once, so its keys come out in byte order whatever the order of the decisions
        const bool refresh = std::exchange(_refreshCatalog, false);
        const bool shutdown = std::exchange(_stopService, false);
        bool sendRequest = false;
        bool sendSetup = false;
        Optional<int64_t> cancel;
        Optional<int64_t> setupCancel;
        if (shutdown) {
            // The service exits on this answer and reports nothing more: what it was doing ends here, and it is gone at once
            if (_run.state == ArtGenRunState::Running && _run.target == ArtGenTarget::Service) {
                _run.state = ArtGenRunState::Cancelled;
                _run.step = 0;
                // Only the running job ends; the others stay Pending and go on when a service polls again
                EndSetJob("the service was stopped");
            }
            if (_setup.state == ArtGenSetupState::Running) {
                _setup.state = ArtGenSetupState::Failed;
                _setup.error = "the service was stopped";
            }
            _lastPollSeconds = -1.0;
            ++_version;
        } else {
            const String instance = StringOr(params, "instance");
            const Optional<int64_t> heldRun = GetParamInt(params, "run");
            const Optional<int64_t> heldSetup = GetParamInt(params, "setup");
            EndLostActions(instance, heldRun, heldSetup);
            PumpSets();
            // A service that still holds an action drops a new one, which would then run for ever
            const bool free = !heldRun && !heldSetup;
            const bool ours = _run.target == ArtGenTarget::Service;
            if (ours && _run.state == ArtGenRunState::Queued && free) {
                sendRequest = true;
                _run.state = ArtGenRunState::Running;
                _run.holder = ArtGenHolder{instance, _lastPollSeconds};
                ++_version;
            } else if (ours && _run.state == ArtGenRunState::Running && _run.cancelRequested) {
                cancel = _run.id;
            }
            if (_setup.state == ArtGenSetupState::Queued && free) {
                sendSetup = true;
                _setup.state = ArtGenSetupState::Running;
                _setup.holder = ArtGenHolder{instance, _lastPollSeconds};
                ++_version;
            } else if (_setup.state == ArtGenSetupState::Running && _setup.cancelRequested) {
                setupCancel = _setup.id;
            }
            // What the editor no longer runs is stopped there too
            if (heldRun && !(ours && _run.state == ArtGenRunState::Running && *heldRun == static_cast<int64_t>(_run.id))) {
                cancel = heldRun;
            }
            if (heldSetup && !(_setup.state == ArtGenSetupState::Running && *heldSetup == static_cast<int64_t>(_setup.id))) {
                setupCancel = heldSetup;
            }
        }

        String reply;
        JsonWriter writer(reply);
        writer.BeginObject();
        if (cancel) {
            writer.Member("cancel", *cancel);
        }
        writer.Member("appRoot", StringView(_appRoot));
        if (refresh) {
            writer.Member("refresh", true);
        }
        if (sendRequest) {
            const bool draft = !_run.presetData.empty();
            writer.Key("request");
            writer.BeginObject();
            writer.Member("count", _run.count);
            writer.Member("id", _run.id);
            if (_run.maxCost) {
                writer.Member("maxCost", *_run.maxCost);
            }
            if (!_run.outDir.empty()) {
                writer.Member("name", StringView(_run.name));
                writer.Member("outDir", StringView(_run.outDir));
            }
            writer.Key("preset");
            if (draft) {
                writer.Raw(StringView(_run.presetData));
            } else {
                writer.Value(StringView(_run.preset));
            }
            if (draft) {
                writer.Member("presetName", StringView(_run.preset));
            }
            if (_run.reference) {
                writer.Key("reference");
                WriteArtGenReference(writer, *_run.reference);
            }
            writer.Key("seed");
            if (_run.seed) {
                writer.Value(*_run.seed);
            } else {
                writer.Null();
            }
            writer.Member("subject", StringView(_run.subject));
            writer.EndObject();
        }
        if (sendSetup) {
            writer.Key("setup");
            writer.BeginObject();
            writer.Member("action", EnumUtils<ArtGenSetupAction>::ToString(_setup.action));
            writer.Member("id", _setup.id);
            writer.EndObject();
        }
        if (setupCancel) {
            writer.Member("setupCancel", *setupCancel);
        }
        if (shutdown) {
            writer.Member("shutdown", true);
        }
        writer.EndObject();
        return reply;
    }

    namespace {

        /// The raw text of the list @p key of a poll; `[]` when it is absent or not a list, as the old document said
        StringView CatalogListText(JsonView params, StringView key, JsonView& list) {
            const Optional<JsonView> member = FindParam(params, key);
            if (member && member->IsArray()) {
                list = *member;
                return member->Raw();
            }
            list = JsonView();
            return "[]";
        }

    }  // namespace

    void ArtGenSession::ReadCatalog(JsonView params) {
        JsonView presets;
        JsonView workflows;
        const StringView presetsText = CatalogListText(params, "presets", presets);
        const StringView workflowsText = CatalogListText(params, "workflows", workflows);
        // The service sends the lists every poll and they change rarely: the same bytes are not read again. A list that only differs in its
        // formatting is read again, which bumps the version and is harmless
        if (presetsText == StringView(_catalogPresets) && workflowsText == StringView(_catalogWorkflows)) {
            return;
        }
        _catalogPresets.assign(presetsText.data(), presetsText.size());
        _catalogWorkflows.assign(workflowsText.data(), workflowsText.size());
        if (_gpu) {
            _gpu->filesListed = false;
        }
        _status.presets.clear();
        for (const JsonView item : presets.Items()) {
            if (!item.IsObject()) {
                continue;
            }
            ArtGenPreset preset;
            preset.name = StringOr(item, "name");
            preset.title = StringOr(item, "title", StringView(preset.name.data(), preset.name.size()));
            preset.source = StringOr(item, "source", "app");
            preset.kind = StringOr(item, "kind", "image");
            preset.provider = StringOr(item, "provider", kArtGenDefaultProvider);
            preset.error = StringOr(item, "error");
            if (const Optional<JsonView> data = FindParam(item, "preset"); data && data->IsObject()) {
                preset.data = SortedTextOf(*data);
                preset.priceFacts = ArtGenPriceFactsOf(*data);
            }
            if (const Optional<JsonView> price = FindParam(item, "price")) {
                preset.price = ArtGenAmountOf(*price, "perImage");
            }
            if (!preset.name.empty()) {
                _status.presets.push_back(std::move(preset));
            }
        }
        _status.workflows.clear();
        for (const JsonView item : workflows.Items()) {
            if (!item.IsObject()) {
                continue;
            }
            ArtGenWorkflow workflow;
            workflow.name = StringOr(item, "name");
            workflow.source = StringOr(item, "source", "engine");
            workflow.kind = StringOr(item, "kind", "image");
            workflow.error = StringOr(item, "error");
            if (const Optional<JsonView> inputs = FindParam(item, "inputs")) {
                workflow.inputs = ReadArtGenWorkflowInputs(*inputs);
            }
            if (!workflow.name.empty()) {
                _status.workflows.push_back(std::move(workflow));
            }
        }
        ++_version;
    }

    void ArtGenSession::ReadProviders(JsonView params) {
        JsonView providers;
        const StringView text = CatalogListText(params, "providers", providers);
        // Cached apart from the lists of the catalog: this one changes with what was spent, and the presets are not read again for that
        if (text == StringView(_catalogProviders)) {
            return;
        }
        _catalogProviders.assign(text.data(), text.size());
        _status.providers = ReadArtGenProviders(providers);
        ++_version;
    }

    ArtGenRun* ArtGenSession::RunOf(JsonView params) {
        const auto id = GetParamInt(params, "id");
        if (id && _run.state == ArtGenRunState::Running && _run.target == ArtGenTarget::Service && *id == static_cast<int64_t>(_run.id)) {
            return &_run;
        }
        return nullptr;
    }

    std::expected<ArtGenStaleAnswer, ControlError> ArtGenSession::HandleProgress(JsonView params) {
        ArtGenRun* run = RunOf(params);
        ArtGenStaleAnswer reply;
        reply.stale = run == nullptr;
        if (run != nullptr) {
            run->image = static_cast<int32_t>(GetParamInt(params, "image").value_or(run->image));
            run->step = static_cast<int32_t>(GetParamInt(params, "step").value_or(0));
            run->steps = static_cast<int32_t>(GetParamInt(params, "steps").value_or(0));
            ++_version;
        }
        return reply;
    }

    bool ArtGenSession::AddRunVariant(ArtGenVariant variant) {
        const auto same = std::find_if(_run.variants.begin(), _run.variants.end(), [&](const ArtGenVariant& known) { return known.seed == variant.seed; });
        if (same != _run.variants.end()) {
            if (same - _run.variants.begin() >= _run.keptVariants) {
                return false;
            }
            _run.variants.erase(same);
            --_run.keptVariants;
        }
        variant.revision = _nextRevision++;
        _run.variants.push_back(std::move(variant));
        _run.image = static_cast<int32_t>(_run.variants.size()) - _run.keptVariants;
        RecordSetImage(_run.variants.back());
        return true;
    }

    std::expected<ArtGenStaleAnswer, ControlError> ArtGenSession::HandleImage(JsonView params) {
        ArtGenRun* run = RunOf(params);
        ArtGenStaleAnswer reply;
        reply.stale = run == nullptr;
        if (run == nullptr) {
            return reply;
        }
        ArtGenVariant variant;
        variant.path = StringOr(params, "path");
        variant.provenancePath = StringOr(params, "provenance");
        variant.kind = StringOr(params, "kind", "image");
        const auto seed = GetParamInt(params, "seed");
        if (variant.path.empty() || !seed) {
            return std::unexpected(InvalidParams("'path' (string) and 'seed' (integer) are required"));
        }
        variant.seed = *seed;
        AddRunVariant(std::move(variant));
        run->step = 0;
        ++_version;
        return reply;
    }

    std::expected<ArtGenStaleAnswer, ControlError> ArtGenSession::HandleDone(JsonView params) {
        ArtGenRun* run = RunOf(params);
        ArtGenStaleAnswer reply;
        reply.stale = run == nullptr;
        if (run == nullptr) {
            return reply;
        }
        const String status = StringOr(params, "status");
        if (status == "ok") {
            run->state = ArtGenRunState::Done;
        } else if (status == "cancelled") {
            run->state = ArtGenRunState::Cancelled;
        } else if (status == "failed") {
            run->state = ArtGenRunState::Failed;
            run->error = StringOr(params, "error", "the service gave no reason");
        } else {
            return std::unexpected(InvalidParams("'status' must be \"ok\", \"failed\" or \"cancelled\""));
        }
        run->step = 0;
        ++_version;
        EndSetJob("cancelled");
        PumpSets();
        return reply;
    }

    std::expected<ArtGenStaleAnswer, ControlError> ArtGenSession::HandleSpendReport(JsonView params) {
        ArtGenRun* run = RunOf(params);
        ArtGenStaleAnswer reply;
        reply.stale = run == nullptr;
        if (run == nullptr) {
            return reply;
        }
        // A report that does not read changes nothing: the run gets a cost only with something in it
        ArtGenRunCost cost = run->cost.value_or(ArtGenRunCost{});
        const String event = StringOr(params, "event");
        if (event == "estimate") {
            const Optional<double> perImage = ArtGenAmountOf(params, "perImage");
            const Optional<double> total = ArtGenAmountOf(params, "total");
            const Optional<int32_t> count = FileCountOf(params, "count");
            const Optional<int32_t> maxExtra = FileCountOf(params, "maxExtra");
            if (!perImage || !total || !count || !maxExtra) {
                return std::unexpected(InvalidParams("the event estimate needs 'perImage' and 'total' (USD) and 'count' and 'maxExtra' (files), each 0 or more"));
            }
            cost.estimate = ArtGenEstimate{*perImage, *total, *count, *maxExtra};
        } else if (event == "budget") {
            Optional<String> reason = GetParamString(params, "reason");
            if (!reason) {
                return std::unexpected(InvalidParams("'reason' (string) is required with the event budget"));
            }
            cost.budgetNote = std::move(*reason);
        } else if (event == "spent") {
            cost.spent = ArtGenAmountOf(params, "amount");
            if (!cost.spent) {
                return std::unexpected(InvalidParams("'amount' (USD, 0 or more) is required with the event spent"));
            }
        } else {
            return std::unexpected(InvalidParams("'event' must be estimate, budget or spent"));
        }
        run->cost = std::move(cost);
        ++_version;
        return reply;
    }

    std::expected<ArtGenStaleAnswer, ControlError> ArtGenSession::HandleSetupReport(JsonView params) {
        const auto id = GetParamInt(params, "id");
        const bool current = id && _setup.state == ArtGenSetupState::Running && *id == static_cast<int64_t>(_setup.id);
        ArtGenStaleAnswer reply;
        reply.stale = !current;
        if (!current) {
            return reply;
        }
        const String event = StringOr(params, "event");
        if (event == "plan") {
            _setup.platform = StringOr(params, "platform");
            _setup.platformNote = StringOr(params, "note");
            _setup.root = StringOr(params, "root");
            _setup.downloadBytes = GetParamInt(params, "downloadBytes").value_or(0);
            _setup.plan.clear();
            if (const Optional<JsonView> steps = FindParam(params, "steps"); steps && steps->IsArray()) {
                for (const JsonView item : steps->Items()) {
                    if (!item.IsObject()) {
                        continue;
                    }
                    ArtGenSetupStep step;
                    step.what = StringOr(item, "what");
                    step.dest = StringOr(item, "dest");
                    step.state = StringOr(item, "state");
                    step.licence = StringOr(item, "licence");
                    step.size = GetParamInt(item, "size").value_or(0);
                    _setup.plan.push_back(std::move(step));
                }
            }
        } else if (event == "step") {
            _setup.current = StringOr(params, "what");
            _setup.done = 0;
            _setup.total = 0;
        } else if (event == "progress") {
            _setup.done = GetParamInt(params, "done").value_or(0);
            _setup.total = GetParamInt(params, "total").value_or(0);
        } else if (event == "log") {
            _setup.log = StringOr(params, "text");
        } else if (event == "done") {
            const Optional<JsonView> ok = FindParam(params, "ok");
            if (!ok || !ok->IsBool()) {
                return std::unexpected(InvalidParams("'ok' (boolean) is required with the event done"));
            }
            const bool succeeded = ok->AsBool().value_or(false);
            _setup.state = succeeded ? ArtGenSetupState::Done : ArtGenSetupState::Failed;
            _setup.error = succeeded ? String() : StringOr(params, "error", "the service gave no reason");
            _setup.current.clear();
        } else {
            return std::unexpected(InvalidParams("'event' must be plan, step, progress, log or done"));
        }
        ++_version;
        return reply;
    }

}  // namespace BECore
