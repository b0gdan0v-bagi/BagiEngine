#include "ArtGenSession.h"

#include <BECore/Audio/AudioSourceComponent.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonTape.h>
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
#include <Widgets/ArtGen/Gpu/ArtGenGpuRun.h>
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
        if (const Optional<JsonView> member = FindParam(preset, "reference")) {
            // The shape check above has refused one that does not read
            if (const auto reference = ReadArtGenReference(*member)) {
                if (const Optional<StringView> outside = ArtGenReferenceOutside(StringView(_appRoot), *reference)) {
                    return std::unexpected(Format(
                        "the preset's reference picture '{}' is not inside the app, so a run would refuse it: copy it into the app and pick it there, or remove the preset's reference", *outside));
                }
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

}  // namespace BECore
