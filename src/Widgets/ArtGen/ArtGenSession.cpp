#include "ArtGenSession.h"

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonMemberMap.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/ModelRendererComponent.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenSessionControl.h>
#include <Widgets/ArtGen/Gpu/ArtGenSessionGpu.h>
#include <Widgets/ArtGen/Inbox/ArtInboxControl.h>
#include <Widgets/ArtGen/Inbox/ArtInboxServer.h>
#include <Widgets/SceneEditor/HierarchyModel.h>
#include <Widgets/TextureEditor/SpriteAtlas.h>
#include <chrono>
#include <cmath>

namespace BECore {

    using namespace ArtGenControl;

    namespace {

        double SteadySeconds() {
            const auto now = std::chrono::steady_clock::now().time_since_epoch();
            return std::chrono::duration<double>(now).count();
        }

        /// Reports to @p service that its call running now wrote @p field of the node's TComponent; nothing without a service or the component
        template <typename TComponent>
        void ReportUsedOn(ControlService* service, const SceneNode& node, StringView field) {
            if (service == nullptr) {
                return;
            }
            if (const auto component = node.GetComponent<TComponent>()) {
                ReportNodeTouched(*service, node, component->GetTypeMeta().typeName, field);
            }
        }

        /// A number of files a report may name
        Optional<int32_t> FileCountOf(JsonView params, StringView key) {
            const Optional<int64_t> count = GetParamInt(params, key);
            if (!count || *count < 0 || *count > std::numeric_limits<int32_t>::max()) {
                return {};
            }
            return static_cast<int32_t>(*count);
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

    }  // namespace

    ArtGenSession::ArtGenSession(Clock clock) : _clock(clock ? std::move(clock) : Clock(&SteadySeconds)) {}

    ArtGenSession::~ArtGenSession() = default;

    void ArtGenSession::SetSelectedNode(IntrusivePtr<SceneNode> node) {
        _selectedNode = std::move(node);
    }

    SceneNode* ArtGenSession::GetSelectedNodeIfAlive() const {
        if (!_selectedNode) {
            return nullptr;
        }
        Scene* scene = CoreManager::GetSceneManager().GetActiveScene();
        return scene != nullptr ? HierarchyModel::FindNode(scene->GetRootNode(), _selectedNode.Get()) : nullptr;
    }

    const ArtGenVariant* ArtGenSession::FindVariant(int64_t seed) const {
        for (const auto& variant : _run.variants) {
            if (variant.seed == seed) {
                return &variant;
            }
        }
        return nullptr;
    }

    StringView ArtGenSession::PresetTextOf(StringView presetData, StringView preset) const {
        if (!presetData.empty()) {
            return presetData;
        }
        const ArtGenPreset* saved = FindPreset(preset);
        return saved != nullptr ? StringView(saved->data) : StringView();
    }

    ArtGenImageSettings ArtGenSession::ImageSettingsOf(StringView presetData, StringView preset) const {
        JsonTape tape;
        if (!tape.Parse(PresetTextOf(presetData, preset))) {
            return {};
        }
        const Optional<JsonView> accept = FindParam(JsonView(tape, 0), "accept");
        if (!accept) {
            return {};
        }
        return ReadArtGenImageSettings(*accept).value_or(ArtGenImageSettings{});
    }

    ArtGenImageSettings ArtGenSession::ImageSettingsOfRun() const {
        return ImageSettingsOf(StringView(_run.presetData), StringView(_run.preset));
    }

    String ArtGenSession::AtlasOf(StringView presetData, StringView preset) const {
        JsonTape tape;
        if (!tape.Parse(PresetTextOf(presetData, preset))) {
            return {};
        }
        const Optional<String> group = GetParamString(JsonView(tape, 0), "atlas");
        return group && IsValidSpriteName(StringView(*group)) ? *group : String();
    }

    String ArtGenSession::AtlasOfRun() const {
        return AtlasOf(StringView(_run.presetData), StringView(_run.preset));
    }

    std::expected<SceneNode*, ControlError> ArtGenSession::NodeToUse(bool useOnSelected) const {
        if (!useOnSelected) {
            return nullptr;
        }
        SceneNode* node = GetSelectedNodeIfAlive();
        if (node == nullptr) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("no node is selected in the scene editor")});
        }
        // Art goes into a component of the node, so what a save would drop refuses it. The editor's lock does not, as it stops no client's write
        if (const StringView refusal = HierarchyModel::UnsavedComponentRefusal(*node); !refusal.empty()) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String(refusal.data(), refusal.size())});
        }
        return node;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::Accept(int64_t seed, StringView sprite, bool useOnSelected, const ArtGenImageSettings* settings, const String* atlas) {
        const ArtGenVariant* variant = FindVariant(seed);
        if (variant == nullptr) {
            return std::unexpected(ControlError{String(kNoVariantCode), Format("the current run has no image of seed {}", seed)});
        }
        return AcceptImageVariant(*variant, sprite, useOnSelected, settings != nullptr ? *settings : ImageSettingsOfRun(), atlas != nullptr ? *atlas : AtlasOfRun());
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptImageVariant(const ArtGenVariant& variant, StringView sprite, bool useOnSelected, const ArtGenImageSettings& settings,
                                                                                      const String& atlas) {
        if (variant.IsAudio()) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("a sound is accepted as a clip (name or clip), not a sprite")});
        }
        if (variant.IsModel()) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("a model is accepted by name, not as a sprite")});
        }
        if (_acceptor == nullptr) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("accepting is not available here")});
        }
        const auto node = NodeToUse(useOnSelected);
        if (!node) {
            return std::unexpected(node.error());
        }
        ArtGenImagePlan plan{settings, {}};
        plan.atlas = atlas;
        auto accepted = _acceptor(variant, sprite, plan, *node);
        if (accepted && *node != nullptr) {
            ReportUsedOn<SpriteRendererComponent>(_registeredOn, **node, "spriteId");
        }
        return accepted;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptSound(int64_t seed, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings, bool useOnSelected) {
        const ArtGenVariant* variant = FindVariant(seed);
        if (variant == nullptr) {
            return std::unexpected(ControlError{String(kNoVariantCode), Format("the current run has no sound of seed {}", seed)});
        }
        return AcceptSoundVariant(*variant, target, settings, useOnSelected);
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptSoundVariant(const ArtGenVariant& variant, const ArtGenSoundTarget& target, const ArtGenSoundSettings& settings,
                                                                                      bool useOnSelected) {
        if (!variant.IsAudio()) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String(variant.IsModel() ? "a model is accepted by name, not as a clip" : "an image is accepted as a sprite, not a clip")});
        }
        if (_soundAcceptor == nullptr) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("accepting a sound is not available here")});
        }
        const auto node = NodeToUse(useOnSelected);
        if (!node) {
            return std::unexpected(node.error());
        }
        auto accepted = _soundAcceptor(variant, target, settings, *node);
        if (accepted && *node != nullptr) {
            ReportUsedOn<AudioSourceComponent>(_registeredOn, **node, "clip");
        }
        return accepted;
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptModel(int64_t seed, StringView name, bool useOnSelected) {
        const ArtGenVariant* variant = FindVariant(seed);
        if (variant == nullptr) {
            return std::unexpected(ControlError{String(kNoVariantCode), Format("the current run has no model of seed {}", seed)});
        }
        return AcceptModelVariant(*variant, name, useOnSelected);
    }

    std::expected<ArtGenAcceptAnswer, ControlError> ArtGenSession::AcceptModelVariant(const ArtGenVariant& variant, StringView name, bool useOnSelected) {
        if (!variant.IsModel()) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("only a model is accepted as a model")});
        }
        if (_modelAcceptor == nullptr) {
            return std::unexpected(ControlError{String(kAcceptFailedCode), String("accepting a model is not available here")});
        }
        const auto node = NodeToUse(useOnSelected);
        if (!node) {
            return std::unexpected(node.error());
        }
        auto accepted = _modelAcceptor(variant, name, *node);
        if (accepted && *node != nullptr) {
            ReportUsedOn<ModelRendererComponent>(_registeredOn, **node, "model");
        }
        return accepted;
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
        Register<&ArtGenSession::HandleCancel>(service, *this, "artgen_cancel");
        Register<&ArtGenSession::HandleAccept>(service, *this, "artgen_accept");
        Register<&ArtGenSession::HandleSetupReport>(service, *this, "artgen_setup_report");
        Register<&ArtGenSession::HandleSetup>(service, *this, "artgen_setup");
        service.RegisterHandler("artgen_state", [this](ControlCall& call) { call.ReplyObject(BuildState()); });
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
        Register<&ArtGenSession::HandleSavePreset>(service, *this, "artgen_save_preset");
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

    std::expected<uint32_t, String> ArtGenSession::Request(StringView preset, StringView subject, int32_t count, Optional<int64_t> seed, bool keepVariants, Optional<ArtGenReference> reference,
                                                           Optional<double> maxCost, Optional<ArtGenTarget> target) {
        for (const auto& known : _status.presets) {
            if (StringView(known.name) == preset && !known.error.empty()) {
                return std::unexpected(Format("the preset '{}' is broken: {}", preset, known.error));
            }
        }
        return Queue(preset, String(), subject, count, seed, keepVariants, std::move(reference), maxCost, target);
    }

    std::expected<uint32_t, String> ArtGenSession::RequestDraft(StringView name, StringView presetText, StringView subject, int32_t count, Optional<int64_t> seed, bool keepVariants,
                                                                Optional<ArtGenReference> reference, Optional<double> maxCost, Optional<ArtGenTarget> target) {
        if (auto shape = CheckArtGenPresetText(presetText); !shape) {
            return std::unexpected(Format("the draft is not a preset: {}", shape.error()));
        }
        return Queue(name.empty() ? StringView("draft") : name, String(presetText), subject, count, seed, keepVariants, std::move(reference), maxCost, target);
    }

    void ArtGenSession::SetReferenceSlot(ArtGenReference reference) {
        if (_referenceSlot && *_referenceSlot == reference) {
            return;
        }
        _referenceSlot = std::move(reference);
        ++_version;
    }

    void ArtGenSession::ClearReferenceSlot() {
        if (_referenceSlot) {
            _referenceSlot.reset();
            ++_version;
        }
    }

    std::expected<ArtGenTarget, String> ArtGenSession::TargetFor(Optional<ArtGenTarget> asked, StringView provider) const {
        const bool comfy = provider == kArtGenDefaultProvider;
        if (!asked) {
            return comfy && GetTarget() == ArtGenTarget::Gpu ? ArtGenTarget::Gpu : ArtGenTarget::Service;
        }
        if (*asked == ArtGenTarget::Gpu) {
            if (!_gpu) {
                return std::unexpected(String("My GPU machine is not available here"));
            }
            if (!comfy) {
                return std::unexpected(Format("only a comfyui preset runs on My GPU machine, not one of '{}'", provider));
            }
        }
        return *asked;
    }

    std::expected<uint32_t, String> ArtGenSession::Queue(StringView preset, String presetData, StringView subject, int32_t count, Optional<int64_t> seed, bool keepVariants,
                                                         Optional<ArtGenReference> reference, Optional<double> maxCost, Optional<ArtGenTarget> asked) {
        // First: the order that lies with the project is the run in work
        BindGpuProject();
        if (IsBusy()) {
            return std::unexpected(String("a run is in work; cancel it or wait"));
        }
        if (preset.empty()) {
            return std::unexpected(String("no preset"));
        }
        const auto target = TargetFor(asked, StringView(ProviderOfPreset(StringView(presetData), preset)));
        if (!target) {
            return std::unexpected(target.error());
        }
        if (*target == ArtGenTarget::Service && IsSetupBusy()) {
            return std::unexpected(String("the generator is being set up; wait for it"));
        }
        if (count < 1 || count > kMaxCount) {
            return std::unexpected(Format("count must be 1 to {}", kMaxCount));
        }
        if (seed && *seed < 0) {
            return std::unexpected(String("seed must not be negative"));
        }
        if (maxCost && !(std::isfinite(*maxCost) && *maxCost >= 0.0)) {
            return std::unexpected(String("maxCost must be a number of USD, 0 or more"));
        }
        ArtGenRun next;
        next.id = _nextId++;
        next.state = ArtGenRunState::Queued;
        next.preset = String(preset);
        next.presetData = std::move(presetData);
        next.subject = String(subject);
        // A run from a picture needs no text, but its files and the Accept field are named after the subject
        if (next.subject.empty() && reference && StringView(reference->mode) == kArtGenReferenceSourceMode) {
            next.subject = String(PathStem(ArtGenReferenceFileName(StringView(reference->image))));
        }
        next.count = count;
        next.seed = seed;
        next.reference = std::move(reference);
        next.maxCost = maxCost;
        next.target = *target;
        // Before the last run is replaced: a refused order leaves it as it was
        if (next.target == ArtGenTarget::Gpu) {
            if (auto sent = SubmitGpuRun(next, false); !sent) {
                return std::unexpected(sent.error());
            }
        }
        // The variants of a set's job belong to its row in the manifest, so the next single run does not carry them
        if (keepVariants && _run.setName.empty()) {
            next.variants = std::move(_run.variants);
        }
        next.keptVariants = static_cast<int32_t>(next.variants.size());
        _run = std::move(next);
        ++_version;
        return _run.id;
    }

    void ArtGenSession::Cancel() {
        if (_run.target == ArtGenTarget::Gpu && IsRunInWork()) {
            _gpu->client.Cancel();
            SyncGpuRun();
            AskGpuFrame();
        } else if (_run.state == ArtGenRunState::Queued || (_run.state == ArtGenRunState::Running && !IsServiceConnected())) {
            // Nobody to stop it through: the service never saw it, or is silent and its late reports are stale
            _run.state = ArtGenRunState::Cancelled;
            _run.step = 0;
            ++_version;
            EndSetJob("cancelled");
            PumpSets();
        } else if (_run.state == ArtGenRunState::Running && !_run.cancelRequested) {
            _run.cancelRequested = true;
            ++_version;
        }
    }

    std::expected<uint32_t, String> ArtGenSession::RequestSetup(ArtGenSetupAction action) {
        if (action == ArtGenSetupAction::None) {
            return std::unexpected(String("no action"));
        }
        if (IsSetupBusy()) {
            return std::unexpected(String("a setup action is in work; wait for it"));
        }
        if (IsBusy()) {
            return std::unexpected(String("a run is in work; cancel it or wait"));
        }
        ArtGenSetup next;
        if (action == ArtGenSetupAction::Install) {
            // The plan the owner agreed to stays on screen while the install runs
            next.platform = std::move(_setup.platform);
            next.platformNote = std::move(_setup.platformNote);
            next.root = std::move(_setup.root);
            next.plan = std::move(_setup.plan);
            next.downloadBytes = _setup.downloadBytes;
        }
        _setup = std::move(next);
        _setup.id = _nextId++;
        _setup.action = action;
        _setup.state = ArtGenSetupState::Queued;
        ++_version;
        return _setup.id;
    }

    const ArtGenWorkflow* ArtGenSession::FindWorkflow(StringView name) const {
        for (const auto& workflow : _status.workflows) {
            if (StringView(workflow.name) == name) {
                return &workflow;
            }
        }
        return nullptr;
    }

    const ArtGenPreset* ArtGenSession::FindPreset(StringView name) const {
        for (const auto& preset : _status.presets) {
            if (StringView(preset.name) == name) {
                return &preset;
            }
        }
        return nullptr;
    }

    const ArtGenProvider* ArtGenSession::FindProvider(StringView name) const {
        if (_gpu && name == kArtGenGpuProvider) {
            return &_gpu->row;
        }
        for (const auto& provider : _status.providers) {
            if (StringView(provider.name) == name) {
                return &provider;
            }
        }
        return nullptr;
    }

    Path ArtGenSession::PresetFile(StringView name) const {
        return _appRoot.empty() ? Path() : Path(StringView(_appRoot)) / "artgen" / "presets" / Format("{}.json", name);
    }

    Optional<String> ArtGenSession::FindAppPresetOfOtherCase(StringView name) const {
        if (HasAppPreset(name)) {
            return {};
        }
        for (const ArtGenPreset& preset : _status.presets) {
            if (StringView(preset.source) == "app" && AsciiText::EqualsIgnoreCase(StringView(preset.name), name)) {
                return preset.name;
            }
        }
        if (!_appRoot.empty()) {
            if (const Optional<String> file = FindFileOfOtherCase(PresetFile(name))) {
                return String(PathStem(StringView(*file)));
            }
        }
        return {};
    }

    bool ArtGenSession::HasAppPreset(StringView name) const {
        const ArtGenPreset* listed = FindPreset(name);
        if (listed != nullptr && StringView(listed->source) == "app") {
            return true;
        }
        if (_appRoot.empty()) {
            return false;
        }
        const Path file = PresetFile(name);
        return IsRegularFile(file.View()) && !FindFileOfOtherCase(file);
    }

    bool ArtGenSession::IsPresetNameTaken(StringView name) const {
        const auto named = [name](const ArtGenPreset& preset) { return AsciiText::EqualsIgnoreCase(StringView(preset.name), name); };
        if (std::any_of(_status.presets.begin(), _status.presets.end(), named)) {
            return true;
        }
        if (_appRoot.empty()) {
            return false;
        }
        const Path file = PresetFile(name);
        return IsRegularFile(file.View()) || FindFileOfOtherCase(file).has_value();
    }

    std::expected<String, String> ArtGenSession::SavePreset(StringView name, StringView presetText) {
        if (!IsValidSpriteName(name)) {
            return std::unexpected(String("a preset name is 1 to 64 of A-Z a-z 0-9 _ -"));
        }
        JsonTape tape;
        if (!tape.Parse(presetText)) {
            return std::unexpected(String("a preset is a JSON object"));
        }
        const JsonView preset(tape, 0);
        if (auto shape = CheckArtGenPresetShape(preset); !shape) {
            return std::unexpected(shape.error());
        }
        if (_appRoot.empty()) {
            return std::unexpected(String("no app root to save into"));
        }
        if (const Optional<String> other = FindAppPresetOfOtherCase(name)) {
            return std::unexpected(OtherCaseError(name, *other));
        }
        if (const Optional<JsonView> member = FindParam(preset, "reference"); member && !member->IsNull()) {
            const auto reference = ReadArtGenReference(*member);
            if (!reference) {
                return std::unexpected(reference.error());
            }
            if (const Optional<StringView> outside = ArtGenReferenceOutside(StringView(_appRoot), *reference)) {
                return std::unexpected(
                    Format("the preset's reference picture '{}' is not inside the app, so a run would refuse it: copy it into the app and pick it there, or remove the preset's reference", *outside));
            }
        }
        const Path path = PresetFile(name);
        const Path folder = path.Parent();
        if (auto made = CreateDirectories(folder); !made) {
            return std::unexpected(Format("cannot make {}: {}", folder.View(), made.error()));
        }
        if (auto written = WriteFileAtomically(path, FormatArtGenPresetFile(preset)); !written) {
            return std::unexpected(written.error());
        }
        // Shown at once as the app's own; the service checks it at the look the next poll asks for
        ArtGenPreset saved;
        saved.name = String(name);
        saved.title = GetParamString(preset, "title").value_or(saved.name);
        saved.source = "app";
        saved.provider = ArtGenProviderOfContent(preset);
        saved.kind = KindOfContent(preset);
        saved.data = String(presetText);
        saved.priceFacts = ArtGenPriceFactsOf(preset);
        auto existing = std::find_if(_status.presets.begin(), _status.presets.end(), [&](const ArtGenPreset& known) { return StringView(known.name) == name; });
        if (existing != _status.presets.end()) {
            // The same content costs the same, and a service whose list does not change by this save is not read again
            if (existing->data == saved.data) {
                saved.price = existing->price;
            }
            *existing = std::move(saved);
        } else {
            _status.presets.push_back(std::move(saved));
        }
        _refreshCatalog = true;
        ReadGpuCatalog();
        ++_version;
        return String(path.View());
    }

    void ArtGenSession::RequestServiceStop() {
        if (IsServiceConnected() && !_stopService) {
            _stopService = true;
            ++_version;
        }
    }

    void ArtGenSession::ClearSetup() {
        if (!IsSetupBusy() && _setup.action != ArtGenSetupAction::None) {
            _setup = ArtGenSetup{};
            ++_version;
        }
    }

    void ArtGenSession::CancelSetup() {
        if (_setup.state == ArtGenSetupState::Queued || (_setup.state == ArtGenSetupState::Running && !IsServiceConnected())) {
            _setup.state = ArtGenSetupState::Failed;
            _setup.error = ArtGenControl::kSetupCancelledText;
            _setup.current.clear();
            ++_version;
        } else if (_setup.state == ArtGenSetupState::Running && !_setup.cancelRequested) {
            _setup.cancelRequested = true;
            ++_version;
        }
    }

    bool ArtGenSession::IsServiceConnected() const {
        return _lastPollSeconds >= 0.0 && _clock() - _lastPollSeconds <= kServiceTimeoutSeconds;
    }

    bool ArtGenSession::IsGeneratorReady() const {
        return IsServiceConnected() && StringView(_status.state) == kGeneratorReady;
    }

    bool ArtGenSession::IsProviderReady(StringView name) const {
        // Needs no service
        if (name == kArtGenGpuProvider) {
            return _gpu && StringView(_gpu->row.state) == kGeneratorReady;
        }
        if (!IsServiceConnected()) {
            return false;
        }
        if (const ArtGenProvider* provider = FindProvider(name)) {
            return StringView(provider->state) == kGeneratorReady;
        }
        if (_status.providers.empty() || name == kArtGenDefaultProvider) {
            return IsGeneratorReady();
        }
        // A provider the list lacks: the service fails the run with its reason, where a job held back would wait for ever
        return true;
    }

    Optional<ArtGenQuote> ArtGenSession::Quote(const ArtGenPreset* saved, ArtGenPriceFacts facts, StringView provider, int32_t runs, int32_t files, const ArtGenReference* sent) const {
        const Optional<ArtGenUnitPrice> unit = ArtGenUnitPriceOf(saved != nullptr ? saved->price : Optional<double>(), facts.referencePictures, FindProvider(provider));
        if (!unit) {
            return {};
        }
        return ArtGenQuote{*unit, runs, files, facts.regenerateExtra, sent != nullptr ? ArtGenPicturesOf(*sent) : facts.referencePictures};
    }

    Optional<ArtGenQuote> ArtGenSession::QuoteOfForm(const ArtGenPresetForm& form, int32_t runs, int32_t files, const ArtGenReference* sent) const {
        // A request by name runs the file as the service has it now, so its row counts
        const ArtGenPreset* saved = form.IsDirty() ? nullptr : FindPreset(StringView(form.GetBaseName()));
        if (saved != nullptr) {
            return Quote(saved, saved->priceFacts, StringView(saved->provider), runs, files, sent);
        }
        return Quote(nullptr, form.GetPriceFacts(), StringView(form.GetProvider()), runs, files, sent);
    }

    Optional<ArtGenQuote> ArtGenSession::QuoteOfSet(const ArtGenSet& set, int32_t runs, int32_t files) const {
        const ArtGenPreset* saved = set.presetData.empty() ? FindPreset(StringView(set.preset)) : nullptr;
        return Quote(saved, saved != nullptr ? saved->priceFacts : set.priceFacts, ProviderOfSet(set), runs, files, set.reference ? &*set.reference : nullptr);
    }

    const ArtGenSpend* ArtGenSession::SpendOf(StringView name) const {
        const ArtGenProvider* provider = FindProvider(name);
        return provider != nullptr && provider->spend ? &*provider->spend : nullptr;
    }

    String ArtGenSession::KindOfContent(JsonView preset) const {
        const String workflowName = GetParamString(preset, "workflow").value_or(String());
        if (!workflowName.empty()) {
            const ArtGenWorkflow* workflow = FindWorkflow(workflowName);
            return workflow != nullptr ? workflow->kind : String();
        }
        const ArtGenProvider* provider = FindProvider(ArtGenProviderOfContent(preset));
        return provider != nullptr && provider->capabilities.kinds.size() == 1 ? provider->capabilities.kinds.front() : String();
    }

    String ArtGenSession::ProviderOfPreset(StringView presetData, StringView preset) const {
        if (!presetData.empty()) {
            JsonTape tape;
            return ArtGenProviderOfContent(tape.Parse(presetData) ? JsonView(tape, 0) : JsonView());
        }
        const ArtGenPreset* saved = FindPreset(preset);
        return saved != nullptr ? saved->provider : String(kArtGenDefaultProvider);
    }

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
        Optional<int64_t> seed;
        if (IsGiven(params, "seed")) {
            seed = GetParamInt(params, "seed");
            if (!seed) {
                return std::unexpected(InvalidParams("'seed' must be an integer"));
            }
        }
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
                return std::unexpected(InvalidParams("'atlas' must be an atlas group name (1 to 64 of A-Z a-z 0-9 _ -) or \"\" for none"));
            }
            atlas = *name;
        }
        request.name = *sprite;
        request.image = settings;
        request.atlas = atlas;
        return accept([&] { return Accept(*seed, *sprite, useOnSelected, &settings, &atlas); });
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

    std::expected<ArtGenSetupQueuedAnswer, ControlError> ArtGenSession::HandleSetup(JsonView params) {
        const auto name = GetParamString(params, "action");
        if (!name) {
            return std::unexpected(InvalidParams("'action' must be a string"));
        }
        if (*name == "cancel") {
            if (!IsSetupBusy()) {
                return std::unexpected(ControlError{String(kNoSetupCode), String("no setup action in work")});
            }
            CancelSetup();
            return ArtGenSetupQueuedAnswer{};
        }
        const auto action = EnumUtils<ArtGenSetupAction>::Cast(StringView(name->data(), name->size()));
        if (!action || *action == ArtGenSetupAction::None) {
            return std::unexpected(InvalidParams("'action' must be Plan, Install, Start, Stop or cancel"));
        }
        auto id = RequestSetup(*action);
        if (!id) {
            return std::unexpected(ControlError{String(kBusyCode), id.error()});
        }
        ArtGenSetupQueuedAnswer reply;
        reply.id = *id;
        reply.serviceConnected = IsServiceConnected();
        return reply;
    }

    std::expected<ArtGenSavedAnswer, ControlError> ArtGenSession::HandleSavePreset(JsonView params) {
        const auto name = GetParamString(params, "name");
        const Optional<JsonView> preset = FindParam(params, "preset");
        if (!name || !preset) {
            return std::unexpected(InvalidParams("'name' (string) and 'preset' (object) are required"));
        }
        auto saved = SavePreset(*name, SortedTextOf(*preset));
        if (!saved) {
            return std::unexpected(InvalidParams(saved.error()));
        }
        ArtGenSavedAnswer reply;
        reply.path = *saved;
        return reply;
    }

    std::expected<ArtGenCancelAnswer, ControlError> ArtGenSession::HandleCancel(JsonView params) {
        if (IsGiven(params, "job") || IsGiven(params, "set") || IsGiven(params, "all")) {
            return CancelFromParams(params);
        }
        if (!IsRunInWork()) {
            return std::unexpected(MakeError(kNoRunCode, String("no run in work")));
        }
        Cancel();
        return ArtGenCancelAnswer{};
    }

    ArtGenStateAnswer ArtGenSession::BuildState() const {
        ArtGenStateAnswer state;
        ArtGenServiceAnswer& service = state.service;
        service.connected = IsServiceConnected();
        service.polls = _pollCount;
        service.state = _status.state;
        service.reason = _status.reason;
        service.generator = _status.generator;
        service.startedHere = _status.startedHere;
        for (const auto& preset : _status.presets) {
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
        for (const auto& provider : _status.providers) {
            service.providers.push_back(MakeArtGenProviderAnswer(provider));
        }
        for (const auto& workflow : _status.workflows) {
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
        run.id = _run.id;
        run.state = String(EnumUtils<ArtGenRunState>::ToString(_run.state));
        run.preset = _run.preset;
        run.draft = !_run.presetData.empty();
        run.subject = _run.subject;
        run.count = _run.count;
        run.seed = _run.seed;
        if (_run.reference) {
            run.reference = MakeArtGenReferenceAnswer(*_run.reference);
        }
        run.image = _run.image;
        run.maxCost = _run.maxCost;
        if (_run.cost) {
            run.cost = MakeCostAnswer(*_run.cost);
        }
        run.step = _run.step;
        run.steps = _run.steps;
        run.error = _run.error;
        run.cancelRequested = _run.cancelRequested;
        if (_run.target == ArtGenTarget::Gpu) {
            run.target = String(kArtGenGpuProvider);
            run.ahead = _run.ahead;
            run.percent = _run.percent;
            if (!_run.note.empty()) {
                run.note = _run.note;
            }
        }
        for (const auto& variant : _run.variants) {
            ArtGenVariantAnswer item;
            item.seed = variant.seed;
            item.path = variant.path;
            item.provenance = variant.provenancePath;
            item.kind = variant.kind;
            run.variants.push_back(std::move(item));
        }

        ArtGenSetupAnswer& setup = state.setup;
        setup.id = _setup.id;
        setup.action = String(EnumUtils<ArtGenSetupAction>::ToString(_setup.action));
        setup.state = String(EnumUtils<ArtGenSetupState>::ToString(_setup.state));
        setup.platform = _setup.platform;
        setup.root = _setup.root;
        setup.downloadBytes = _setup.downloadBytes;
        for (const auto& step : _setup.plan) {
            ArtGenSetupStepAnswer item;
            item.what = step.what;
            item.state = step.state;
            item.size = step.size;
            item.licence = step.licence;
            setup.plan.push_back(std::move(item));
        }
        setup.current = _setup.current;
        setup.done = _setup.done;
        setup.total = _setup.total;
        setup.log = _setup.log;
        setup.error = _setup.error;
        setup.cancelRequested = _setup.cancelRequested;

        state.sets = BuildSetSummaries();
        state.appRoot = _appRoot;
        if (_gpu) {
            AddArtGenGpuState(*_gpu, state);
            state.target = String(GetTarget() == ArtGenTarget::Gpu ? kArtGenGpuProvider : kArtGenDefaultProvider);
        }
        return state;
    }

}  // namespace BECore
