#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Resource/ResourceManager.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenDrag.h>
#include <Widgets/ArtGen/ArtGenPanelModel.h>
#include <Widgets/ArtGen/Gpu/ArtGenGpuStage.h>
#include <Widgets/ArtGen/Sets/ArtGenSet.h>

namespace BECore {

    namespace {

        constexpr StringView kShapeMode = "structure";
        constexpr StringView kUseOnSelectedTip = "Put the sprite on the SpriteRendererComponent of the node selected in the Scene Editor";
        constexpr StringView kModelUseOnSelectedTip = "Put the model on the ModelRendererComponent of the node selected in the Scene Editor";
        constexpr StringView kSelectANodeTip = "Select a node in the Scene Editor first";
        constexpr StringView kNothingDrawn = "Nothing is drawn: Accept would refuse this picture";
        constexpr StringView kPlaceholderName = "<name>";
        constexpr size_t kMoreSize = 32;
        constexpr size_t kStageSize = 96;
        constexpr StringView kWaitsForService = "Waiting for the service to take the request...";

    }  // namespace

    int32_t ArtGenPanelModel::ModeIndexOf(StringView mode) {
        for (size_t i = 0; i < kArtGenReferenceModes.size(); ++i) {
            if (kArtGenReferenceModes[i].mode == mode) {
                return static_cast<int32_t>(i);
            }
        }
        return -1;
    }

    void ArtGenPanelModel::InitRunRows() {
        for (const ArtGenReferenceModeRow& mode : kArtGenReferenceModes) {
            _view.ref.modes.emplace_back().label = String(mode.mode);
        }
        _view.accept.note = Format("Trim and downscale the image as set above and write it into the app: {} + .artgen.json and the sprite in config/TextureLibrary.xml. Both are in git.",
                                   ArtGenGameFile(kPlaceholderName, kKindImage));
        _view.accept.useOnSelectedTip = String(kSelectANodeTip);
    }

    StringView ArtGenPanelModel::PresetKind() const {
        StringView kind;
        if (const ArtGenWorkflow* workflow = FormWorkflow()) {
            kind = StringView(workflow->kind);
        } else if (const ArtGenProvider* provider = FormProvider(); provider != nullptr && provider->capabilities.kinds.size() == 1) {
            // Without a workflow only a provider of one kind says which
            kind = StringView(provider->capabilities.kinds.front());
        }
        if (kind == kKindAudio) {
            return kKindAudio;
        }
        return kind == kKindModel ? kKindModel : kKindImage;
    }

    bool ArtGenPanelModel::PresetMakesImages() const {
        return PresetKind() == kKindImage;
    }

    void ArtGenPanelModel::RunReference(StringView argument) {
        ArtGenSession& session = GetSession();
        if (argument == ArtGenPanelArgs::kUseFile) {
            const Optional<ArtGenReference>& slot = session.GetReferenceSlot();
            const StringView mode = slot ? StringView(slot->mode) : kShapeMode;
            const StringView root(session.GetAppRoot());
            Optional<ArtGenReference> typed = ArtGenReferenceOfTypedPath(root, StringView(_view.ref.typedPath), mode);
            const String file = typed ? ArtGenReferenceFilePath(root, StringView(typed->image)) : String();
            const auto info = typed ? GetFileInfo(Path(file)) : Optional<FileInfo>();
            _view.ref.fileMissing = !info || info->kind != FileKind::File;
            if (!_view.ref.fileMissing) {
                // The person's own choice, so its picture loads from outside the content too
                CoreManager::GetFileSystem().AllowPickedFile(Path(file));
                session.SetReferenceSlot(std::move(*typed));
            }
        } else if (argument == ArtGenPanelArgs::kClear) {
            session.ClearReferenceSlot();
        } else if (argument == ArtGenPanelArgs::kUseSprite || argument == ArtGenPanelArgs::kUseShape) {
            if (!_acceptedSprite.empty()) {
                const StringView mode = argument == ArtGenPanelArgs::kUseShape ? kShapeMode : kArtGenReferenceInitMode;
                session.SetReferenceSlot(ArtGenReferenceOfSprite(StringView(_acceptedSprite), mode));
            }
        }
    }

    void ArtGenPanelModel::ApplyRefEdits() {
        ArtGenRefView& view = _view.ref;
        if (StringView(view.typedPath) != StringView(_typedPathSeen)) {
            _typedPathSeen = view.typedPath;
            view.fileMissing = false;
        }
        ArtGenSession& session = GetSession();
        const Optional<ArtGenReference>& slot = session.GetReferenceSlot();
        // A view made from another slot (Use as reference filled it since) holds no edit: it would undo that
        if (!slot || slot != _refShown) {
            return;
        }
        const ArtGenReferenceModeRow& row = ArtGenReferenceModeOf(StringView(slot->mode));
        const float shownWeight = static_cast<float>(slot->weight.value_or(row.defaultWeight));
        const bool modeMoved = view.modeIndex != ModeIndexOf(StringView(slot->mode)) && view.modeIndex >= 0 && static_cast<size_t>(view.modeIndex) < kArtGenReferenceModes.size();
        if (modeMoved) {
            session.SetReferenceSlot(ArtGenReferenceWithMode(*slot, kArtGenReferenceModes[view.modeIndex].mode));
        } else if (view.weight != shownWeight) {
            ArtGenReference changed = *slot;
            changed.weight = static_cast<double>(std::clamp(view.weight, row.minWeight, row.maxWeight));
            session.SetReferenceSlot(std::move(changed));
        }
    }

    void ArtGenPanelModel::RefreshRef() {
        ArtGenRefView& view = _view.ref;
        const Optional<ArtGenReference>& slot = GetSession().GetReferenceSlot();
        _refShown = slot;
        view.has = slot.has_value();
        view.hasWeight = FormTakesWeight();
        RefreshModeRows(view.modes);
        if (!slot) {
            view.name.clear();
            view.mode.clear();
            view.modeIndex = -1;
            view.modeTip.clear();
            view.weight = 0.0f;
            return;
        }
        const ArtGenReferenceModeRow& row = ArtGenReferenceModeOf(StringView(slot->mode));
        char more[kMoreSize];
        FormatArtGenReferenceMore(*slot, more, sizeof(more));
        view.name = Format("{}{}", ArtGenReferenceFileName(StringView(slot->image)), static_cast<const char*>(more));
        view.mode = slot->mode;
        view.modeIndex = ModeIndexOf(StringView(slot->mode));
        view.modeTip = String(row.tip);
        view.weight = static_cast<float>(slot->weight.value_or(row.defaultWeight));
    }

    void ArtGenPanelModel::RunRun(StringView argument) {
        ArtGenSession& session = GetSession();
        _runStale = true;
        if (argument == ArtGenPanelArgs::kCancel) {
            if (session.IsSingleRunInWork()) {
                session.Cancel();
            }
            return;
        }
        if (argument != ArtGenPanelArgs::kGenerate) {
            return;
        }
        ArtGenRunView& view = _view.run;
        if (session.IsBusy() || _form.IsEmpty() || !HasRunInput() || IsGenerateGated()) {
            return;
        }
        const int32_t count = std::clamp(view.count, 1, ArtGenSession::kMaxCount);
        const Optional<int64_t> seed = view.randomSeed ? Optional<int64_t>() : Optional<int64_t>(std::max<int64_t>(view.seed, 0));
        // A saved preset goes by name, so its provenance names the file; anything else goes inline as a draft
        const Optional<ArtGenReference> reference = ArtGenSlotToSend(session.GetReferenceSlot(), PresetKind(), FormTakesWeight());
        auto result = _form.IsDirty() ? session.RequestDraft(StringView(_form.name), StringView(_form.ToJsonText()), StringView(view.subject), count, seed, view.keepVariants, reference)
                                      : session.Request(StringView(_form.GetBaseName()), StringView(view.subject), count, seed, view.keepVariants, reference);
        _requestError = result ? String() : result.error();
    }

    void ArtGenPanelModel::UpdateRun(bool sessionMoved) {
        ArtGenSession& session = GetSession();
        ArtGenRunView& view = _view.run;
        view.count = std::clamp(view.count, 1, ArtGenSession::kMaxCount);
        view.seed = std::max<int64_t>(view.seed, 0);
        view.images = PresetMakesImages();
        view.takesReference = PresetKind() != kKindAudio;
        view.gated = IsGenerateGated();
        // Not with the texts below: a service that goes silent moves no version, yet a set that waited for its provider holds Generate off again
        const bool busy = session.IsBusy();
        view.setRunning = busy && !session.IsSingleRunInWork();
        view.setWaiting = view.setRunning && !session.IsRunInWork();
        view.canGenerate = !busy && !_form.IsEmpty() && HasRunInput() && !view.gated;
        // Nor this one: a silent service answers no Cancel, so the button is back, and it ends the run itself
        const ArtGenRun& run = session.GetRun();
        view.cancelRequested = run.cancelRequested && (run.target == ArtGenTarget::Gpu || session.IsServiceConnected());
        if (!view.takesReference) {
            _referencePanel.DropThumbnail();
        }
        if (sessionMoved || _runStale) {
            _runStale = false;
            RefreshRunTexts();
            RefreshRef();
        }
        UpdatePrice();
        if (run.setName.empty()) {
            SyncThumbnails(run);
        } else {
            // The last job of a set stays in the run: its variants are the set's drafts, judged and accepted on the Set tab
            DropThumbnails();
        }
    }

    bool ArtGenPanelModel::IsGenerateGated() const {
        const ArtGenSession& session = GetSession();
        // With no service a request waits for one, so it is not held here
        if (_form.IsEmpty()) {
            return false;
        }
        if (RunsOnGpu()) {
            return !session.IsProviderReady(kArtGenGpuProvider);
        }
        return session.IsServiceConnected() && !session.IsProviderReady(StringView(_form.GetProvider()));
    }

    bool ArtGenPanelModel::HasRunInput() const {
        return !_view.run.subject.empty() || (PresetKind() == kKindModel && GetSession().GetReferenceSlot().has_value());
    }

    void ArtGenPanelModel::UpdatePrice() {
        const ArtGenSession& session = GetSession();
        const Optional<ArtGenReference>& slot = session.GetReferenceSlot();
        const ArtGenReference* sent = _view.run.images && slot ? &*slot : nullptr;
        // "My GPU machine" charges nothing
        const Optional<ArtGenQuote> quote = _form.IsEmpty() || RunsOnGpu() ? Optional<ArtGenQuote>() : session.QuoteOfForm(_form, 1, _view.run.count, sent);
        const ArtGenSpend* spend = quote ? session.SpendOf(StringView(_form.GetProvider())) : nullptr;
        char text[kArtGenPriceTextSize] = {};
        char spendText[kArtGenPriceTextSize] = {};
        char overText[kArtGenPriceTextSize] = {};
        ArtGenPriceView& view = _view.price;
        view.shown = quote.has_value();
        view.hasSpend = spend != nullptr;
        view.spendUnknown = spend != nullptr && !spend->error.empty();
        view.overLimit = false;
        if (quote) {
            FormatArtGenQuote(*quote, text, sizeof(text));
        }
        if (spend != nullptr) {
            FormatArtGenSpend(*spend, spendText, sizeof(spendText));
            view.overLimit = FormatArtGenOverLimit(*quote, *spend, overText, sizeof(overText));
        }
        // An assignment of the same text allocates nothing
        view.text.assign(text);
        view.spend.assign(spendText);
        view.overText.assign(overText);
    }

    void ArtGenPanelModel::RefreshRunCost() {
        const Optional<ArtGenRunCost>& cost = GetSession().GetRun().cost;
        ArtGenRunView& view = _view.run;
        view.hasEstimate = cost && cost->estimate;
        view.estimateText.clear();
        if (view.hasEstimate) {
            const ArtGenEstimate& estimate = *cost->estimate;
            view.estimateText = Format("This run costs up to ${:.4f}: {} file(s) at up to ${:.4f} each", estimate.total, estimate.count, estimate.perImage);
            if (estimate.maxExtra > 0) {
                view.estimateText += Format(", and up to {} extra", estimate.maxExtra);
            }
        }
        view.hasBudgetNote = cost && !cost->budgetNote.empty();
        view.budgetText = view.hasBudgetNote ? Format("Stopped for the budget: {}", cost->budgetNote) : String();
        view.hasSpent = cost && cost->spent;
        view.spentText = view.hasSpent ? Format("Spent: ${:.4f}", *cost->spent) : String();
    }

    void ArtGenPanelModel::RefreshRunTexts() {
        ArtGenSession& session = GetSession();
        const ArtGenRun& run = session.GetRun();
        ArtGenRunView& view = _view.run;
        view.singleRunInWork = session.IsSingleRunInWork();
        RefreshRunCost();
        view.requestError = _requestError;
        view.hasRequestError = !_requestError.empty();
        view.state = run.state;
        view.isSetJob = !run.setName.empty();
        view.setJobText = view.isSetJob ? Format("job {} of set {} (see the Set tab)", run.jobName, run.setName) : String();
        const int32_t made = static_cast<int32_t>(run.variants.size()) - run.keptVariants;
        view.progress = run.GetFraction();
        view.hasSounds = std::any_of(run.variants.begin(), run.variants.end(), [](const ArtGenVariant& variant) { return variant.IsAudio(); });
        view.hasModels = std::any_of(run.variants.begin(), run.variants.end(), [](const ArtGenVariant& variant) { return variant.IsModel(); });
        view.hasImages = !view.hasSounds && !view.hasModels && !run.variants.empty();
        // Before the first file the run says no kind; the preset it was sent with does
        const bool models = view.hasModels || (run.variants.empty() && PresetKind() == kKindModel);
        const char* const noun = models ? "model" : "image";
        const bool gpu = run.target == ArtGenTarget::Gpu;
        const bool inWork = run.state == ArtGenRunState::Queued || run.state == ArtGenRunState::Running;
        char stage[kStageSize] = {};
        if (gpu && inWork) {
            FormatArtGenGpuStage(session, stage, sizeof(stage));
        }
        if (run.state != ArtGenRunState::Running) {
            view.progressText.clear();
        } else {
            view.progressText = gpu ? String(static_cast<const char*>(stage)) : Format("{} {} of {}, step {} of {}", noun, made + 1, run.count, run.step, run.steps);
        }
        view.queuedText = String(gpu && run.state == ArtGenRunState::Queued ? StringView(static_cast<const char*>(stage)) : kWaitsForService);
        // A failed run shows its error as the failure itself
        view.noteText = !gpu || run.state == ArtGenRunState::Failed ? String() : (inWork ? run.note : run.error);
        view.hasNote = !view.noteText.empty();
        view.doneText = run.state == ArtGenRunState::Done ? Format("{} {}(s) of \"{}\"", run.variants.size(), noun, run.subject) : String();
        view.failedText = run.state == ArtGenRunState::Failed ? Format("Failed: {}", run.error) : String();
        view.cancelledText = run.state == ArtGenRunState::Cancelled ? Format("Cancelled; {} {}(s) kept", run.variants.size(), noun) : String();
    }

    void ArtGenPanelModel::UpdateAccept() {
        ArtGenSession& session = GetSession();
        ArtGenAcceptView& view = _view.accept;
        const ArtGenVariant* variant = _selectedSeed ? session.FindVariant(*_selectedSeed) : nullptr;
        const bool haveNode = session.GetSelectedNodeIfAlive() != nullptr;
        view.haveNode = haveNode;
        // A set's job run is not of this tab, so its subject names nothing here
        if (const ArtGenRun& run = session.GetRun(); run.setName.empty() && run.id != _nameRunId) {
            _nameRunId = run.id;
            FollowSubject();
        }
        const StringView nodeTip = !haveNode ? kSelectANodeTip : (variant != nullptr && variant->IsModel() ? kModelUseOnSelectedTip : kUseOnSelectedTip);
        if (StringView(view.useOnSelectedTip) != nodeTip) {
            view.useOnSelectedTip = String(nodeTip);
        }
        if (!haveNode) {
            view.useOnSelected = false;
        }
        view.spriteValid = IsValidSpriteName(StringView(view.sprite));
        view.nameWarning = !view.spriteValid && !view.sprite.empty();
        view.hasPick = variant != nullptr;
        view.hasAccepted = !_acceptedSprite.empty() && _view.run.images;
        if (_acceptStale || _acceptShownSeed != _selectedSeed) {
            _noticeStale = _noticeStale || _acceptStale;
            _acceptStale = false;
            _acceptShownSeed = _selectedSeed;
            view.seedText = _selectedSeed ? Format("seed {}", *_selectedSeed) : String();
            view.message = _acceptMessage;
            view.hasMessage = !_acceptMessage.empty();
            view.messageStyle = _acceptFailed ? PanelTextStyle::Error : PanelTextStyle::Success;
        }
        if (variant != nullptr && !variant->IsAudio() && !variant->IsModel()) {
            RefreshAcceptSummary(*variant);
        }
        RefreshReplaceNotice(variant);
    }

    void ArtGenPanelModel::FollowSubject() {
        String& name = _view.accept.sprite;
        if (!name.empty() && name != _autoName) {
            return;  // typed by the person
        }
        // "White Knight!" -> "white_knight"
        _autoName = ArtGenNameFromSubject(StringView(GetSession().GetRun().subject));
        name = _autoName;
    }

    void ArtGenPanelModel::RefreshAcceptSummary(const ArtGenVariant& variant) {
        ArtGenAcceptView& view = _view.accept;
        if (_boundsRevision != variant.revision) {
            _boundsRevision = variant.revision;
            _summaryValid = false;
            _drawn.reset();
            view.summary.clear();
            auto pixels = ReadArtGenPng(Path(variant.path));
            if (pixels) {
                _imageWidth = static_cast<int32_t>(pixels->width);
                _imageHeight = static_cast<int32_t>(pixels->height);
                _drawn = DrawnBounds(*pixels);
                if (!_drawn) {
                    view.summary = String(kNothingDrawn);
                    view.summaryStyle = PanelTextStyle::Error;
                    _summaryValid = true;
                }
            } else {
                view.summary = pixels.error();
                view.summaryStyle = PanelTextStyle::Error;
                _summaryValid = true;
            }
            view.hasSummary = !view.summary.empty();
        }
        const ArtGenImageSettings& settings = _form.GetImageAccept();
        if (_summaryValid && (!_drawn || _summarySettings == settings)) {
            return;
        }
        _summarySettings = settings;
        _summaryValid = true;
        const ArtGenIntRect bounds = *_drawn;
        auto frame = MakeArtGenFrame(Span<const ArtGenIntRect>(&bounds, 1), _imageWidth, _imageHeight, settings);
        view.summaryStyle = frame ? PanelTextStyle::Disabled : PanelTextStyle::Error;
        view.summary = frame ? Format("drawn {} x {}, written {} x {}", bounds.w, bounds.h, frame->outWidth, frame->outHeight) : frame.error();
        view.hasSummary = !view.summary.empty();
    }

    void ArtGenPanelModel::RunAccept(StringView argument) {
        if (argument == ArtGenPanelArgs::kSound) {
            AcceptSound();
            return;
        }
        if (argument == ArtGenPanelArgs::kModel) {
            AcceptModel();
            return;
        }
        if (argument != ArtGenPanelArgs::kImage || !_selectedSeed) {
            return;
        }
        ArtGenAcceptView& view = _view.accept;
        if (!IsValidSpriteName(StringView(view.sprite))) {
            return;
        }
        const ArtGenImageSettings settings = _form.GetImageAccept();
        const bool useOnSelected = view.useOnSelected && GetSession().GetSelectedNodeIfAlive() != nullptr;
        NoteImageAccepted(StringView(view.sprite), GetSession().Accept(*_selectedSeed, StringView(view.sprite), useOnSelected, &settings));
    }

    void ArtGenPanelModel::AcceptModel() {
        const ArtGenVariant* variant = _selectedSeed ? GetSession().FindVariant(*_selectedSeed) : nullptr;
        const ArtGenAcceptView& view = _view.accept;
        if (variant == nullptr || !variant->IsModel() || !IsValidSpriteName(StringView(view.sprite))) {
            return;
        }
        const bool useOnSelected = view.useOnSelected && GetSession().GetSelectedNodeIfAlive() != nullptr;
        const auto result = GetSession().AcceptModel(*_selectedSeed, StringView(view.sprite), useOnSelected);
        _acceptStale = true;
        _acceptFailed = !result.has_value();
        _acceptedSprite.clear();
        _acceptMessage = result ? Format("Accepted as {}; {} model(s) reloaded", result->model.value_or(String()), result->reloadedModels.value_or(0)) : result.error().message;
    }

    void ArtGenPanelModel::OnVariantDropped(const ArtGenVariantDropEvent& event) {
        if (event.result == nullptr) {
            return;
        }
        ArtGenSession& session = GetSession();
        const ArtGenDragPayload& payload = event.payload;
        if (payload.kind == ArtGenDragKind::Audio) {
            *event.result = ArtGenDropResult{false, String(kArtGenSoundIsNotASprite)};
            return;
        }
        std::expected<ArtGenAcceptAnswer, ControlError> result;
        if (payload.set[0] == '\0') {
            // Exactly the Accept button: the form's settings, the preset's atlas group, no node
            const ArtGenImageSettings settings = _form.GetImageAccept();
            result = session.Accept(payload.seed, event.sprite, false, &settings);
        } else {
            result = session.AcceptSetVariant(StringView(payload.set), StringView(payload.job), payload.seed, event.sprite);
        }
        NoteImageAccepted(event.sprite, result);
        *event.result = ArtGenDropResult{result.has_value(), _acceptMessage};
    }

    void ArtGenPanelModel::NoteImageAccepted(StringView sprite, const std::expected<ArtGenAcceptAnswer, ControlError>& result) {
        _acceptStale = true;
        _acceptFailed = !result.has_value();
        _acceptedSprite.clear();
        if (!result) {
            _acceptMessage = result.error().message;
            return;
        }
        _acceptedSprite = String(sprite);
        _acceptMessage = Format("Accepted as '{}' ({}); {} sprite(s) reloaded", sprite, result->texturePath.value_or(String()), result->reloadedSprites.value_or(0));
        if (result->atlas) {
            _acceptMessage += Format("; atlas '{}' repacked ({}x{})", result->atlas->name, result->atlas->width, result->atlas->height);
        }
    }

    void ArtGenPanelModel::ApplyNotedClicks() {
        ArtGenSession& session = GetSession();
        if (const Optional<int64_t> picked = std::exchange(_pickedSeed, Optional<int64_t>())) {
            if (_selectedSeed != picked) {
                _acceptMessage.clear();
                _acceptedSprite.clear();
                _acceptStale = true;
                _preview.Reset();
                _previewError.clear();
                _soundAcceptStale = true;
            }
            _selectedSeed = picked;
            FollowSubject();
        }
        if (const Optional<int64_t> dice = std::exchange(_diceSeed, Optional<int64_t>())) {
            _view.run.randomSeed = false;
            _view.run.seed = *dice;
        }
        if (const Optional<int32_t> row = std::exchange(_playRow, Optional<int32_t>())) {
            if (*row < 0) {
                StopSound();
            } else if (static_cast<size_t>(*row) < _sounds.size()) {
                const SoundRow& sound = _sounds[*row];
                if (sound.clip && sound.clip->GetState() == ResourceState::Loaded) {
                    PlaySound(*sound.clip, *row);
                }
            }
        }
        if (const Optional<int64_t> seed = std::exchange(_referenceSeed, Optional<int64_t>())) {
            const ArtGenVariant* variant = session.FindVariant(*seed);
            if (variant != nullptr && !variant->IsAudio() && !variant->IsModel()) {
                if (auto reference = ArtGenReferenceOfVariant(StringView(session.GetAppRoot()), kKindImage, StringView(variant->path))) {
                    session.SetReferenceSlot(std::move(*reference));
                }
            }
        }
    }

    void ArtGenPanelModel::SyncThumbnails(const ArtGenRun& run) {
        // Keep the thumbnails of the variants still in the run (a run that kept them), drop the rest, load the new ones
        bool same = _thumbnailPaths.size() <= run.variants.size();
        for (size_t i = 0; same && i < _thumbnailPaths.size(); ++i) {
            same = _thumbnailPaths[i] == run.variants[i].path && _thumbnailRevisions[i] == run.variants[i].revision;
        }
        if (!same) {
            DropThumbnails();
        }
        auto& resources = CoreManager::GetResourceManager();
        while (_thumbnails.size() < run.variants.size()) {
            const ArtGenVariant& variant = run.variants[_thumbnails.size()];
            // A sound and a model have no picture, so their slot stays empty: each kind has a list of its own
            _thumbnails.push_back(variant.IsAudio() || variant.IsModel() ? ResourceHandle<ITexture>() : resources.Load<ITexture>(StringView(variant.path.data(), variant.path.size())));
            _thumbnailPaths.push_back(variant.path);
            _thumbnailRevisions.push_back(variant.revision);
            // Read once with the thumbnail: the service's image report carries no verdict, its provenance file does
            _verdicts.push_back(variant.IsAudio() ? ArtGenVerdict() : ReadArtGenVerdict(Path(variant.provenancePath)));
        }
    }

    void ArtGenPanelModel::DropThumbnails() {
        // The images of a run are seen once: keeping them in the cache would hold every generated texture until the editor closes
        auto& resources = CoreManager::GetResourceManager();
        for (size_t i = 0; i < _thumbnailPaths.size(); ++i) {
            if (_thumbnails[i]) {
                resources.Evict(StringView(_thumbnailPaths[i].data(), _thumbnailPaths[i].size()));
            }
        }
        _thumbnails.clear();
        _thumbnailPaths.clear();
        _thumbnailRevisions.clear();
        _verdicts.clear();
    }

}  // namespace BECore
