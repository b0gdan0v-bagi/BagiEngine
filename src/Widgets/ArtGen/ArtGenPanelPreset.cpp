#include <BECore/Text/Utf8.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/Icons/IconsLucide.h>

namespace BECore {

    namespace {

        constexpr StringView kNoPreset = "(no preset)";
        constexpr StringView kDirtyMark = " *";
        constexpr StringView kEngineSource = "engine";
        constexpr StringView kAppSource = "app";
        constexpr StringView kUnsavedChanges = "unsaved changes";
        constexpr StringView kNotSavedYet = "not saved yet";
        constexpr StringView kModeNotTaken = "The preset's provider has no such mode";
        constexpr StringView kNoSize = "(the provider's own)";
        constexpr StringView kComfyTitle = "ComfyUI";

        /// Copies a text the view holds into a buffer of the form, cut at a character boundary to fit with its terminator; true when the buffer changed
        template <size_t TSize>
        bool CopyIntoBuffer(StringView text, char (&buffer)[TSize]) {
            if (text == StringView(buffer)) {
                return false;
            }
            const StringView cut = Utf8::CutToBytes(text, TSize - 1);
            std::copy(cut.begin(), cut.end(), buffer);
            buffer[cut.size()] = '\0';
            return true;
        }

        bool AssignIfChanged(StringView text, String& out) {
            if (text == StringView(out)) {
                return false;
            }
            out.assign(text.data(), text.size());
            return true;
        }

        int32_t IndexOfMaxSize(int32_t maxSize) {
            const auto& options = ArtGenImageSettings::kMaxSizeOptions;
            for (size_t i = 0; i < options.size(); ++i) {
                if (options[i] == maxSize) {
                    return static_cast<int32_t>(i);
                }
            }
            return -1;
        }

        String MaxSizeText(int32_t maxSize) {
            return maxSize == 0 ? String("original size") : Format("{} px", maxSize);
        }

        int32_t DefaultSideOf(const Vector<ArtGenWorkflowInput>* inputs, StringView name) {
            const ArtGenWorkflowInput* input = inputs != nullptr ? FindArtGenWorkflowInput(*inputs, name) : nullptr;
            return input != nullptr && input->defaultValue.kind == ArtGenInputKind::Integer ? static_cast<int32_t>(input->defaultValue.integer) : 0;
        }

        String SizeText(int32_t width, int32_t height) {
            return Format("{} x {}", width, height);
        }

    }  // namespace

    void ArtGenPanelModel::SetFormMessage(String message, bool isError) {
        _formMessage = std::move(message);
        _formMessageIsError = isError;
        _presetStale = true;
    }

    void ArtGenPanelModel::SaveForm(StringView name) {
        const bool own = StringView(_form.GetBaseSource()) == kAppSource && name == StringView(_form.GetBaseName());
        const bool confirmed = name == StringView(_replaceName) && _form.GetRevision() == _replaceRevision;
        if (!own && !confirmed && GetSession().HasAppPreset(name)) {
            _replaceName.assign(name.data(), name.size());
            _replaceRevision = _form.GetRevision();
            SetFormMessage(Format("The preset '{}' already exists. Save again to replace it", name), true);
            return;
        }
        _replaceName.clear();
        auto saved = GetSession().SavePreset(name, StringView(_form.ToJsonText()));
        if (!saved) {
            SetFormMessage(std::move(saved.error()), true);
            return;
        }
        CopyIntoBuffer(name, _form.name);
        _form.MarkSaved();
        SetFormMessage(Format("Saved {}", *saved), false);
    }

    void ArtGenPanelModel::TakeFreeName() {
        const ArtGenSession& session = GetSession();
        const String base(_form.name);
        String candidate = base;
        for (int32_t number = 2; session.IsPresetNameTaken(StringView(candidate)); ++number) {
            const String suffix = Format("_{}", number);
            candidate = Format("{}{}", Utf8::CutToBytes(StringView(base), ArtGenPresetForm::kNameSize - 1 - suffix.size()), suffix);
        }
        if (CopyIntoBuffer(StringView(candidate), _form.name)) {
            _form.Touch();
        }
    }

    void ArtGenPanelModel::LoadFirstPreset() {
        if (!_form.IsEmpty()) {
            return;
        }
        const ArtGenServiceStatus& status = GetSession().GetServiceStatus();
        for (const ArtGenPreset& preset : status.presets) {
            if (preset.error.empty() && !preset.data.empty()) {
                _form.Load(preset);
                return;
            }
        }
        if (!status.workflows.empty()) {
            _form.New(StringView(status.workflows.front().name));
            TakeFreeName();
        }
    }

    void ArtGenPanelModel::RunPreset(StringView argument) {
        ArtGenSession& session = GetSession();
        const auto& workflows = session.GetServiceStatus().workflows;
        if (argument == ArtGenPanelArgs::kNew) {
            if (!workflows.empty()) {
                _form.New(StringView(workflows.front().name));
                TakeFreeName();
                SetFormMessage(String(), false);
            }
            return;
        }
        if (_form.IsEmpty()) {
            return;
        }
        if (argument == ArtGenPanelArgs::kDuplicate) {
            _form.Duplicate();
            TakeFreeName();
            SetFormMessage(String(), false);
        } else if (argument == ArtGenPanelArgs::kSave) {
            SaveForm(StringView(_form.name));
        } else if (argument == ArtGenPanelArgs::kSaveAs) {
            if (IsValidSpriteName(StringView(_view.preset.saveAsName))) {
                SaveForm(StringView(_view.preset.saveAsName));
            }
        } else if (argument == ArtGenPanelArgs::kRevert) {
            if (_form.HasBase() && _form.IsDirty()) {
                _form.Revert();
                SetFormMessage(String(), false);
            }
        } else if (argument == ArtGenPanelArgs::kResetSize) {
            _form.width = 0;
            _form.height = 0;
            _form.Touch();
        } else if (argument == ArtGenPanelArgs::kAcceptDefaults) {
            _form.ClearImageAccept();
        } else if (argument == ArtGenPanelArgs::kTakeSlot) {
            const Optional<ArtGenReference>& slot = session.GetReferenceSlot();
            const ArtGenProvider* provider = FormProvider();
            if (slot && ArtGenTakesReferenceMode(provider, StringView(slot->mode))) {
                _form.SetReference(provider != nullptr ? ArtGenReferenceTakenBy(*slot, provider->capabilities) : *slot);
            }
        } else if (argument == ArtGenPanelArgs::kRemoveReference) {
            _form.ClearReference();
        }
    }

    void ArtGenPanelModel::OpenSaveAs() {
        // A Save as that was held back closed the popup: the second one starts from the same name
        const bool held = !_replaceName.empty() && _form.GetRevision() == _replaceRevision;
        _view.preset.saveAsName = held ? _replaceName : String(_form.name);
    }

    void ArtGenPanelModel::InitPresetRows() {
        for (const int32_t option : ArtGenImageSettings::kMaxSizeOptions) {
            _view.preset.accept.maxSizes.push_back(MaxSizeText(option));
        }
        for (const ArtGenReferenceModeRow& mode : kArtGenReferenceModes) {
            _view.presetRef.modes.emplace_back().label = String(mode.mode);
        }
    }

    void ArtGenPanelModel::ApplyPresetEdits() {
        // A view made from an older form (a command or a slot changed it since) holds no edit: it would undo that change
        if (_form.IsEmpty() || _form.GetRevision() != _formRevision) {
            return;
        }
        ArtGenPresetView& view = _view.preset;
        ArtGenSession& session = GetSession();
        const ArtGenServiceStatus& status = session.GetServiceStatus();
        if (view.index != _shownIndex) {
            // Picking another preset drops what the form had unsaved, so no other edit of this frame is applied
            const bool picked = view.index >= 0 && static_cast<size_t>(view.index) < status.presets.size() && !status.presets[view.index].data.empty();
            if (picked) {
                _form.Load(status.presets[view.index]);
                SetFormMessage(String(), false);
                return;
            }
            view.index = _shownIndex;
        }
        bool touched = CopyIntoBuffer(StringView(view.name), _form.name);
        touched = AssignIfChanged(StringView(view.title), _form.title) || touched;
        touched = AssignIfChanged(StringView(view.prompt), _form.prompt) || touched;
        touched = AssignIfChanged(StringView(view.negative), _form.negative) || touched;
        if (view.providerIndex != _shownProviderIndex && view.providerIndex >= 0 && static_cast<size_t>(view.providerIndex) < view.providers.size()) {
            if (touched) {
                _form.Touch();
            }
            // The switch drops what the new provider cannot take, so no other edit of this frame is applied
            PickProvider(view.providerIndex);
            return;
        }
        const ArtGenProvider* provider = FormProvider();
        if (view.hasSizeList && provider != nullptr && view.sizeIndex != _shownSizeIndex && view.sizeIndex >= 0 && static_cast<size_t>(view.sizeIndex) < provider->capabilities.sizes.size()) {
            const ArtGenPictureSize& size = provider->capabilities.sizes[view.sizeIndex];
            _form.width = size.width;
            _form.height = size.height;
            touched = true;
        }
        if (view.hasSize && (view.width != _shownWidth || view.height != _shownHeight)) {
            _form.width = std::clamp(view.width, 1, ArtGenPresetForm::kMaxImageSide);
            _form.height = std::clamp(view.height, 1, ArtGenPresetForm::kMaxImageSide);
            touched = true;
        }
        if (touched) {
            _form.Touch();
        }
        if (view.workflowIndex != _shownWorkflowIndex && view.workflowIndex >= 0 && static_cast<size_t>(view.workflowIndex) < _workflowOfRow.size()) {
            // By name: a poll since the rows were made may have dropped or moved workflows
            const String& name = _workflowOfRow[view.workflowIndex];
            const auto workflow = eastl::find_if(status.workflows.begin(), status.workflows.end(), [&name](const ArtGenWorkflow& candidate) { return candidate.name == name; });
            if (workflow != status.workflows.end() && workflow->error.empty()) {
                _form.SetWorkflow(StringView(workflow->name), &*workflow);
            }
        }

        ArtGenImageSettings settings = _form.GetImageAccept();
        const ArtGenImageSettingsView& accept = view.accept;
        settings.trim = accept.trim;
        settings.padding = std::clamp(accept.padding, ArtGenImageSettings::kMinPadding, ArtGenImageSettings::kMaxPadding);
        if (accept.maxSizeIndex != _shownMaxSizeIndex && accept.maxSizeIndex >= 0 && static_cast<size_t>(accept.maxSizeIndex) < ArtGenImageSettings::kMaxSizeOptions.size()) {
            settings.maxSize = ArtGenImageSettings::kMaxSizeOptions[accept.maxSizeIndex];
        }
        if (settings != _form.GetImageAccept()) {
            _form.SetImageAccept(settings);
        }
        ApplyPresetRefEdits();
    }

    void ArtGenPanelModel::ApplyPresetRefEdits() {
        const Optional<ArtGenReference>& own = _form.GetReference();
        if (!own) {
            return;
        }
        const ArtGenPresetRefView& view = _view.presetRef;
        const bool modeMoved = view.modeIndex != _shownRefModeIndex && view.modeIndex >= 0 && static_cast<size_t>(view.modeIndex) < kArtGenReferenceModes.size();
        const bool imageMoved = StringView(view.image) != StringView(own->image);
        const bool weightMoved = view.weight != _shownRefWeight;
        if (!modeMoved && !imageMoved && !weightMoved) {
            return;
        }
        ArtGenReference changed = *own;
        if (imageMoved) {
            changed.image = view.image;
        }
        if (modeMoved) {
            changed = ArtGenReferenceWithMode(std::move(changed), kArtGenReferenceModes[view.modeIndex].mode);
        } else if (weightMoved) {
            const ArtGenReferenceModeRow& row = ArtGenReferenceModeOf(StringView(own->mode));
            changed.weight = static_cast<double>(std::clamp(view.weight, row.minWeight, row.maxWeight));
        }
        _form.SetReference(changed);
    }

    void ArtGenPanelModel::RefreshWorkflowRows(const ArtGenWorkflow* current) {
        ArtGenPresetView& view = _view.preset;
        const auto& workflows = GetSession().GetServiceStatus().workflows;
        view.workflows.clear();
        _workflowOfRow.clear();
        view.workflowIndex = -1;
        for (const ArtGenWorkflow& workflow : workflows) {
            // A variant that a map of its base reaches is not picked by hand, unless the preset already names it
            if (workflow.IsReferenceVariant() && &workflow != current) {
                continue;
            }
            if (&workflow == current) {
                view.workflowIndex = static_cast<int32_t>(view.workflows.size());
            }
            ArtGenComboRow& row = view.workflows.emplace_back();
            row.label = Format("{}{}  ({}, {})", workflow.error.empty() ? "" : ICON_LC_CIRCLE_ALERT " ", workflow.name, workflow.kind, workflow.source);
            row.enabled = workflow.error.empty();
            row.tooltip = workflow.error;
            _workflowOfRow.push_back(workflow.name);
        }
    }

    void ArtGenPanelModel::RefreshPreset() {
        ArtGenSession& session = GetSession();
        const ArtGenServiceStatus& status = session.GetServiceStatus();
        ArtGenPresetView& view = _view.preset;
        const bool empty = _form.IsEmpty();
        const bool dirty = !empty && _form.IsDirty();

        view.rows.clear();
        view.index = -1;
        for (size_t i = 0; i < status.presets.size(); ++i) {
            const ArtGenPreset& preset = status.presets[i];
            ArtGenComboRow& row = view.rows.emplace_back();
            const char* const kindIcon = StringView(preset.kind) == kKindAudio ? ICON_LC_AUDIO_LINES " " : (StringView(preset.kind) == kKindModel ? ICON_LC_BOX " " : "");
            row.label =
                Format("{}{}{}  ({}{})", preset.error.empty() ? "" : ICON_LC_CIRCLE_ALERT " ", kindIcon, preset.title, preset.name, StringView(preset.source) == kEngineSource ? ", engine" : "");
            row.enabled = !preset.data.empty();
            row.tooltip = preset.error;
            if (!empty && preset.name == _form.GetBaseName()) {
                view.index = static_cast<int32_t>(i);
            }
        }
        _shownIndex = view.index;
        view.preview = empty ? String(kNoPreset) : Format("{}{}", StringView(_form.name), dirty ? kDirtyMark : StringView());
        view.hasForm = !empty;
        view.canNew = !status.workflows.empty();
        view.dirty = dirty;
        view.canRevert = _form.HasBase() && dirty;
        view.savedHere = !dirty && StringView(_form.GetBaseSource()) == kAppSource;
        view.engineStarter = !empty && !dirty && StringView(_form.GetBaseSource()) == kEngineSource;
        view.stateText = String(_form.HasBase() ? kUnsavedChanges : kNotSavedYet);
        view.message = _formMessage;
        view.hasMessage = !_formMessage.empty();
        view.messageStyle = _formMessageIsError ? PanelTextStyle::Error : PanelTextStyle::Success;
        const ArtGenPreset* base = session.FindPreset(StringView(_form.GetBaseName()));
        view.hasBaseError = base != nullptr && !base->error.empty() && !dirty;
        view.baseError = view.hasBaseError ? base->error : String();
        view.noList = status.presets.empty() && status.workflows.empty();

        view.name = _form.name;
        view.title = _form.title;
        view.prompt = _form.prompt;
        view.negative = _form.negative;

        RefreshProviderRows();
        const ArtGenProvider* provider = FormProvider();
        const ArtGenWorkflow* workflow = FormWorkflow();
        view.usesWorkflows = !empty && ArtGenUsesWorkflows(StringView(_form.GetProvider()), provider);
        view.takesNegative = !empty && ArtGenTakesNegative(provider);
        RefreshWorkflowRows(workflow);
        _shownWorkflowIndex = view.workflowIndex;
        view.workflowPreview = _form.GetWorkflow();
        view.knownWorkflow = workflow != nullptr;
        view.unknownWorkflow = view.usesWorkflows && workflow == nullptr;
        view.unknownWorkflowText = view.unknownWorkflow ? Format("The service does not know the workflow '{}'", _form.GetWorkflow()) : String();
        view.hasSettings = !empty && (view.usesWorkflows ? workflow != nullptr : provider != nullptr);
        view.isAudio = PresetKind() == kKindAudio;
        view.isModel = PresetKind() == kKindModel;
        RefreshSize(provider, workflow);

        const ArtGenImageSettings& settings = _form.GetImageAccept();
        ArtGenImageSettingsView& accept = view.accept;
        accept.trim = settings.trim;
        accept.padding = settings.padding;
        accept.maxSizeIndex = IndexOfMaxSize(settings.maxSize);
        accept.maxSizeText = MaxSizeText(settings.maxSize);
        accept.overridden = _form.HasImageAccept();
        _shownMaxSizeIndex = accept.maxSizeIndex;

        RefreshPresetRef();
    }

    void ArtGenPanelModel::RefreshProviderRows() {
        ArtGenPresetView& view = _view.preset;
        const ArtGenSession& session = GetSession();
        const auto& providers = session.GetServiceStatus().providers;
        view.providers.clear();
        view.providerIndex = -1;
        view.providerPreview = _form.GetProvider();
        for (size_t i = 0; i < providers.size(); ++i) {
            const ArtGenProvider& provider = providers[i];
            ArtGenComboRow& row = view.providers.emplace_back();
            row.label = Format("{}  ({})", provider.title, provider.name);
            row.tooltip = provider.reason;
            if (!_form.IsEmpty() && provider.name == _form.GetProvider()) {
                view.providerIndex = static_cast<int32_t>(i);
                view.providerPreview = provider.title;
            }
        }
        _comfyRow = -1;
        _gpuRow = -1;
        if (session.IsGpuEnabled()) {
            const bool comfy = !_form.IsEmpty() && StringView(_form.GetProvider()) == kArtGenDefaultProvider;
            const bool comfyListed = std::any_of(providers.begin(), providers.end(), [](const ArtGenProvider& provider) { return StringView(provider.name) == kArtGenDefaultProvider; });
            // The row that goes back from "My GPU machine", where a service of this computer can be had
            if (!comfyListed && (session.IsLocalServiceAvailable() || session.IsServiceConnected())) {
                _comfyRow = static_cast<int32_t>(view.providers.size());
                view.providers.emplace_back().label = String(kComfyTitle);
                if (comfy) {
                    view.providerIndex = _comfyRow;
                    view.providerPreview = String(kComfyTitle);
                }
            }
            if (const ArtGenProvider* gpu = session.FindProvider(kArtGenGpuProvider)) {
                _gpuRow = static_cast<int32_t>(view.providers.size());
                ArtGenComboRow& row = view.providers.emplace_back();
                row.label = gpu->title;
                row.tooltip = gpu->reason;
                if (comfy && RunsOnGpu()) {
                    view.providerIndex = _gpuRow;
                    view.providerPreview = gpu->title;
                }
            }
        }
        view.choosesProvider = view.providers.size() > 1 || _gpuRow >= 0;
        _shownProviderIndex = view.providerIndex;
    }

    void ArtGenPanelModel::RefreshSize(const ArtGenProvider* provider, const ArtGenWorkflow* workflow) {
        ArtGenPresetView& view = _view.preset;
        const Vector<ArtGenWorkflowInput>* inputs = FormInputs();
        const bool listed = provider != nullptr && !provider->capabilities.sizes.empty();
        if (view.usesWorkflows) {
            view.hasSize = workflow != nullptr && workflow->HasSize();
        } else {
            view.hasSize = !_form.IsEmpty() && provider != nullptr &&
                           (listed || (inputs != nullptr && FindArtGenWorkflowInput(*inputs, "width") != nullptr && FindArtGenWorkflowInput(*inputs, "height") != nullptr));
        }
        view.width = _form.width > 0 ? _form.width : DefaultSideOf(inputs, "width");
        view.height = _form.height > 0 ? _form.height : DefaultSideOf(inputs, "height");
        _shownWidth = view.width;
        _shownHeight = view.height;
        view.sizeOverridden = _form.width > 0;

        view.hasSizeList = view.hasSize && listed;
        view.sizes.clear();
        view.sizeIndex = -1;
        if (view.hasSizeList) {
            for (const ArtGenPictureSize& size : provider->capabilities.sizes) {
                if (size.width == view.width && size.height == view.height) {
                    view.sizeIndex = static_cast<int32_t>(view.sizes.size());
                }
                view.sizes.push_back(SizeText(size.width, size.height));
            }
        }
        view.sizePreview = view.width > 0 && view.height > 0 ? SizeText(view.width, view.height) : String(kNoSize);
        _shownSizeIndex = view.sizeIndex;
    }

    void ArtGenPanelModel::RefreshModeRows(Vector<ArtGenComboRow>& rows) const {
        const ArtGenProvider* provider = FormProvider();
        for (size_t i = 0; i < rows.size() && i < kArtGenReferenceModes.size(); ++i) {
            const ArtGenReferenceModeRow& mode = kArtGenReferenceModes[i];
            rows[i].enabled = ArtGenTakesReferenceMode(provider, mode.mode);
            const StringView tip = rows[i].enabled ? StringView(mode.tip) : kModeNotTaken;
            rows[i].tooltip.assign(tip.data(), tip.size());
        }
    }

    const ArtGenProvider* ArtGenPanelModel::FormProvider() const {
        return GetSession().FindProvider(StringView(_form.GetProvider()));
    }

    const ArtGenWorkflow* ArtGenPanelModel::FormWorkflow() const {
        if (_form.IsEmpty() || !ArtGenUsesWorkflows(StringView(_form.GetProvider()), FormProvider())) {
            return nullptr;
        }
        return GetSession().FindWorkflow(StringView(_form.GetWorkflow()));
    }

    const Vector<ArtGenWorkflowInput>* ArtGenPanelModel::FormInputs() const {
        const ArtGenProvider* provider = FormProvider();
        if (_form.IsEmpty() || ArtGenUsesWorkflows(StringView(_form.GetProvider()), provider)) {
            const ArtGenWorkflow* workflow = FormWorkflow();
            return workflow != nullptr ? &workflow->inputs : nullptr;
        }
        return provider != nullptr ? &provider->inputs : nullptr;
    }

    bool ArtGenPanelModel::FormTakesWeight() const {
        return ArtGenTakesReferenceWeight(FormProvider());
    }

    void ArtGenPanelModel::RefreshPresetRef() {
        ArtGenPresetRefView& view = _view.presetRef;
        const Optional<ArtGenReference>& own = _form.GetReference();
        view.has = own.has_value();
        view.unreadable = _form.HasUnreadableReference();
        const Optional<ArtGenReference>& slot = GetSession().GetReferenceSlot();
        view.canTake = slot && ArtGenTakesReferenceMode(FormProvider(), StringView(slot->mode));
        view.hasWeight = FormTakesWeight();
        RefreshModeRows(view.modes);
        view.canRemove = view.has || view.unreadable;
        if (!own) {
            view.mode.clear();
            view.modeIndex = -1;
            view.modeTip.clear();
            view.image.clear();
            view.imageTip.clear();
            view.moreText.clear();
        } else {
            const ArtGenReferenceModeRow& row = ArtGenReferenceModeOf(StringView(own->mode));
            view.mode = own->mode;
            view.modeIndex = ModeIndexOf(StringView(own->mode));
            view.modeTip = String(row.tip);
            view.image = own->image;
            view.imageTip = String(ArtGenReferenceFileName(StringView(own->image)));
            view.moreText = own->moreImages.empty() ? String() : Format("And {} more picture(s) of the style", own->moreImages.size());
            view.weight = static_cast<float>(own->weight.value_or(row.defaultWeight));
        }
        view.hasMore = !view.moreText.empty();
        _shownRefModeIndex = view.modeIndex;
        _shownRefWeight = view.weight;
    }

}  // namespace BECore
