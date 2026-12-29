#pragma once

// What `GeneratePanel.xml` binds to: the view structs of `ArtGenPanelModel`, which makes them

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/PanelAssets/PanelElements.h>
#include <Widgets/ArtGen/ArtGenImage.h>
#include <Widgets/ArtGen/ArtGenSession.h>
#include <Widgets/ArtGen/ArtGenSound.h>
#include <cstdint>

namespace BECore {

    /// Which service line the panel shows: the control API is off, the bridge was started and has not polled yet, nothing polls, a service polls
    /// with the form's provider ready or not, or none of these matter because the form's run goes to "My GPU machine" (`ArtGenGpuView`)
    CORE_ENUM(ArtGenServiceLine, uint8_t, ControlOff, Starting, NotConnected, Ready, NotReady, Gpu)

    /// The line above everything: whether the service talks to the editor and what the form's provider does
    struct ArtGenServiceView {
        BE_CLASS(ArtGenServiceView)

        BE_REFLECT_FIELD ArtGenServiceLine line = ArtGenServiceLine::ControlOff;
        BE_REFLECT_FIELD String statusText;
        BE_REFLECT_FIELD PanelTextStyle statusStyle = PanelTextStyle::Warning;
        /// Start the service turned the control API on and it is still off
        BE_REFLECT_FIELD bool controlFailed = false;
        BE_REFLECT_FIELD bool connected = false;
        BE_REFLECT_FIELD bool ready = false;
        /// The Start button: the control API is off or no service polls
        BE_REFLECT_FIELD bool canStart = false;
        BE_REFLECT_FIELD String startTip;
        /// How to run the bridge by hand, with the control API's port; shown while no service polls
        BE_REFLECT_FIELD String byHandText;
        BE_REFLECT_FIELD String bridgeError;
        BE_REFLECT_FIELD bool hasBridgeError = false;
        /// Why the form's provider is not ready, as the service said
        BE_REFLECT_FIELD String reason;
        BE_REFLECT_FIELD bool hasReason = false;
        /// The form's provider is installed and run on the service's machine: setup, Start and Stop are of use
        BE_REFLECT_FIELD bool localSetup = true;
        /// The generator was started by a setup action, so Stop can end it
        BE_REFLECT_FIELD bool startedHere = false;
        BE_REFLECT_FIELD bool setupBusy = false;
        /// A run or a set is in work
        BE_REFLECT_FIELD bool runBusy = false;
    };

    /// "My GPU machine" as the panel shows it while the form's run goes there: its line in place of the service's, and the sign-in
    struct ArtGenGpuView {
        BE_CLASS(ArtGenGpuView)

        BE_REFLECT_FIELD bool chosen = false;
        BE_REFLECT_FIELD String statusText;
        BE_REFLECT_FIELD PanelTextStyle statusStyle = PanelTextStyle::Disabled;
        /// What the server says of the machine
        BE_REFLECT_FIELD String note;
        BE_REFLECT_FIELD bool hasNote = false;
        /// Why the server cannot be used, or the last trouble with it
        BE_REFLECT_FIELD String notice;
        BE_REFLECT_FIELD bool hasNotice = false;
        /// No sign-in, or the server refused its token: the address field and Paste token are shown
        BE_REFLECT_FIELD bool needsSignIn = false;
        BE_REFLECT_FIELD bool signedIn = false;
        BE_REFLECT_FIELD String signedInText;
        /// The address field; no field of the panel holds a token
        BE_REFLECT_FIELD String address;
        BE_REFLECT_FIELD String error;
        BE_REFLECT_FIELD bool hasError = false;
    };

    /// One step of the install plan: the tooltip names its licence and where it goes
    struct ArtGenPlanRow {
        BE_CLASS(ArtGenPlanRow)

        BE_REFLECT_FIELD String what;
        BE_REFLECT_FIELD String state;
        /// Always `Disabled`: a table column takes its colour from a field of the row, and the plan's state is muted
        BE_REFLECT_FIELD PanelTextStyle stateStyle = PanelTextStyle::Disabled;
        BE_REFLECT_FIELD String size;
        BE_REFLECT_FIELD String tooltip;
    };

    /// The setup of a local generator: a plan, an install with its progress, a start or a stop
    struct ArtGenSetupView {
        BE_CLASS(ArtGenSetupView)

        BE_REFLECT_FIELD bool busy = false;
        /// What the busy action does ("Installing the generator...")
        BE_REFLECT_FIELD String doing;
        BE_REFLECT_FIELD String current;
        BE_REFLECT_FIELD bool hasCurrent = false;
        BE_REFLECT_FIELD bool hasProgress = false;
        BE_REFLECT_FIELD float progress = 0.0f;
        BE_REFLECT_FIELD String progressText;
        BE_REFLECT_FIELD String log;
        BE_REFLECT_FIELD bool hasLog = false;
        BE_REFLECT_FIELD bool cancelShown = false;
        BE_REFLECT_FIELD bool cancelRequested = false;
        BE_REFLECT_FIELD bool failed = false;
        BE_REFLECT_FIELD String error;
        /// What a finished start or stop said (a generator started by hand is left alone)
        BE_REFLECT_FIELD String doneLog;
        BE_REFLECT_FIELD bool hasDoneLog = false;
        /// A setup request the session refused
        BE_REFLECT_FIELD String setupError;
        BE_REFLECT_FIELD bool hasSetupError = false;
        /// Set up... (the generator is not installed and no plan is shown) and Start (it is installed and not running)
        BE_REFLECT_FIELD bool notInstalled = false;
        BE_REFLECT_FIELD bool notRunning = false;
        /// Set up and Start are off while a run is in work
        BE_REFLECT_FIELD bool canAct = false;
        /// Set up or Start is shown and off
        BE_REFLECT_FIELD bool blocked = false;
        BE_REFLECT_FIELD bool planShown = false;
        BE_REFLECT_FIELD Vector<ArtGenPlanRow> plan;
        BE_REFLECT_FIELD String platformText;
        BE_REFLECT_FIELD String rootText;
        /// A step installs from source, so PyPI adds to the download
        BE_REFLECT_FIELD bool fromSource = false;
        BE_REFLECT_FIELD String downloadSize;
        BE_REFLECT_FIELD String downloadTip;
    };

    /// A row of a combo over one of the service's lists or a fixed table: its text, whether it can be picked, and why not
    struct ArtGenComboRow {
        BE_CLASS(ArtGenComboRow)

        BE_REFLECT_FIELD String label;
        BE_REFLECT_FIELD bool enabled = true;
        BE_REFLECT_FIELD String tooltip;
    };

    /// What Accept does to an image, as the form says: drawn in the preset's Settings and again in the Accept section of the Generate tab
    struct ArtGenImageSettingsView {
        BE_CLASS(ArtGenImageSettingsView)

        BE_REFLECT_FIELD bool trim = true;
        BE_REFLECT_FIELD int32_t padding = ArtGenImageSettings::kDefaultPadding;
        /// An index into `maxSizes` (`ArtGenImageSettings::kMaxSizeOptions`); -1 for a value a file set that is not a choice
        BE_REFLECT_FIELD int32_t maxSizeIndex = -1;
        BE_REFLECT_FIELD Vector<String> maxSizes;
        BE_REFLECT_FIELD String maxSizeText;
        /// The form sets its own: Defaults is shown
        BE_REFLECT_FIELD bool overridden = false;
    };

    /// The preset section above the tabs: the bar (combo, New, Duplicate, Save, Save as, Revert), its state and the form's fields
    struct ArtGenPresetView {
        BE_CLASS(ArtGenPresetView)

        /// The game's presets, then the engine's starters: a broken one is disabled with its error
        BE_REFLECT_FIELD Vector<ArtGenComboRow> rows;
        BE_REFLECT_FIELD int32_t index = -1;
        /// `name *` while unsaved, `(no preset)` before the service said what there is
        BE_REFLECT_FIELD String preview;
        BE_REFLECT_FIELD bool hasForm = false;
        BE_REFLECT_FIELD bool canNew = false;
        BE_REFLECT_FIELD bool dirty = false;
        BE_REFLECT_FIELD bool canRevert = false;
        /// Saved in the game and unchanged: Save is off
        BE_REFLECT_FIELD bool savedHere = false;
        /// An engine starter, unchanged: Save makes it the game's own
        BE_REFLECT_FIELD bool engineStarter = false;
        /// `unsaved changes` or `not saved yet`, shown while dirty
        BE_REFLECT_FIELD String stateText;
        BE_REFLECT_FIELD String message;
        BE_REFLECT_FIELD PanelTextStyle messageStyle = PanelTextStyle::Success;
        BE_REFLECT_FIELD bool hasMessage = false;
        /// The service's verdict on the saved file the form came from
        BE_REFLECT_FIELD String baseError;
        BE_REFLECT_FIELD bool hasBaseError = false;
        /// The service has not listed presets or workflows yet
        BE_REFLECT_FIELD bool noList = false;

        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String title;
        BE_REFLECT_FIELD String prompt;
        BE_REFLECT_FIELD String negative;
        BE_REFLECT_FIELD bool takesNegative = false;

        /// The providers the service lists, one not ready with its reason as the tooltip
        BE_REFLECT_FIELD Vector<ArtGenComboRow> providers;
        BE_REFLECT_FIELD int32_t providerIndex = -1;
        BE_REFLECT_FIELD String providerPreview;
        /// The service lists more than one: the combo is shown
        BE_REFLECT_FIELD bool choosesProvider = false;
        /// The form's provider takes a workflow
        BE_REFLECT_FIELD bool usesWorkflows = false;

        /// The service's workflows without the variants a map of their base reaches, unless the form names one
        BE_REFLECT_FIELD Vector<ArtGenComboRow> workflows;
        BE_REFLECT_FIELD int32_t workflowIndex = -1;
        BE_REFLECT_FIELD String workflowPreview;
        /// The form's provider takes a workflow and names one the service does not describe: no Settings
        BE_REFLECT_FIELD bool unknownWorkflow = false;
        BE_REFLECT_FIELD String unknownWorkflowText;
        /// The service described where the Settings come from: the workflow, or the provider that has none
        BE_REFLECT_FIELD bool hasSettings = false;
        BE_REFLECT_FIELD bool isAudio = false;
        BE_REFLECT_FIELD bool isModel = false;
        BE_REFLECT_FIELD bool hasSize = false;
        /// The defaults of the workflow or the provider while the form sets none; a write is clamped to 1..`ArtGenPresetForm::kMaxImageSide`
        BE_REFLECT_FIELD int32_t width = 0;
        BE_REFLECT_FIELD int32_t height = 0;
        BE_REFLECT_FIELD bool sizeOverridden = false;
        /// The provider lists the sizes it makes: a combo of them instead of the two numbers
        BE_REFLECT_FIELD bool hasSizeList = false;
        BE_REFLECT_FIELD Vector<String> sizes;
        /// -1 for a size the provider does not list
        BE_REFLECT_FIELD int32_t sizeIndex = -1;
        BE_REFLECT_FIELD String sizePreview;
        BE_REFLECT_FIELD ArtGenImageSettingsView accept;

        /// The name field of the Save-as dropdown, filled from the form when it opens
        BE_REFLECT_FIELD String saveAsName;
        BE_REFLECT_FIELD bool saveAsValid = false;
    };

    /// The reference the preset file carries (its Settings' Reference section)
    struct ArtGenPresetRefView {
        BE_CLASS(ArtGenPresetRefView)

        BE_REFLECT_FIELD bool has = false;
        /// The file has a `reference` the form cannot read: kept as it is until replaced or removed
        BE_REFLECT_FIELD bool unreadable = false;
        /// The mode's name, for the conditions of the two weight sliders
        BE_REFLECT_FIELD String mode;
        BE_REFLECT_FIELD int32_t modeIndex = -1;
        BE_REFLECT_FIELD Vector<ArtGenComboRow> modes;
        BE_REFLECT_FIELD String modeTip;
        BE_REFLECT_FIELD String image;
        /// The image's file name
        BE_REFLECT_FIELD String imageTip;
        /// How many further pictures (`moreImages`) the reference has; no control edits them
        BE_REFLECT_FIELD String moreText;
        BE_REFLECT_FIELD bool hasMore = false;
        /// The mode's default while the form sets none; a mode change drops the form's
        BE_REFLECT_FIELD float weight = 0.0f;
        /// The preset's provider has reference weights
        BE_REFLECT_FIELD bool hasWeight = true;
        BE_REFLECT_FIELD bool canTake = false;
        BE_REFLECT_FIELD bool canRemove = false;
    };

    /// The reference slot of the session (the Reference section of the Generate tab): the picture the next single Generate starts from
    struct ArtGenRefView {
        BE_CLASS(ArtGenRefView)

        /// The path field of Use file: relative to the game root, or absolute
        BE_REFLECT_FIELD String typedPath;
        /// Use file found no such file; kept until the text changes
        BE_REFLECT_FIELD bool fileMissing = false;
        BE_REFLECT_FIELD bool has = false;
        /// The picture's file name, and how many further pictures go with it
        BE_REFLECT_FIELD String name;
        BE_REFLECT_FIELD String mode;
        BE_REFLECT_FIELD int32_t modeIndex = -1;
        BE_REFLECT_FIELD Vector<ArtGenComboRow> modes;
        BE_REFLECT_FIELD String modeTip;
        /// The mode's default while the slot sets none; a mode change drops the slot's
        BE_REFLECT_FIELD float weight = 0.0f;
        /// The form's provider has reference weights; without them the slot keeps its own and a run goes without it
        BE_REFLECT_FIELD bool hasWeight = true;
    };

    /// The Generate tab's form and the state of its run
    struct ArtGenRunView {
        BE_CLASS(ArtGenRunView)

        BE_REFLECT_FIELD String subject;
        /// 1..`ArtGenSession::kMaxCount`
        BE_REFLECT_FIELD int32_t count = 4;
        BE_REFLECT_FIELD bool randomSeed = true;
        /// Not below 0; sent only without a random seed
        BE_REFLECT_FIELD int64_t seed = 0;
        BE_REFLECT_FIELD bool keepVariants = false;
        /// The preset makes images: the reference has a mode and a weight
        BE_REFLECT_FIELD bool images = true;
        /// The preset makes images or models: the Reference section is shown
        BE_REFLECT_FIELD bool takesReference = true;
        BE_REFLECT_FIELD bool canGenerate = false;
        /// A run of this tab is in work: Cancel is shown
        BE_REFLECT_FIELD bool singleRunInWork = false;
        BE_REFLECT_FIELD bool cancelRequested = false;
        /// A set holds the session: Generate is off until it ends
        BE_REFLECT_FIELD bool setRunning = false;
        /// That set has no job in work: it waits, for as long as what it waits for takes
        BE_REFLECT_FIELD bool setWaiting = false;
        /// What makes the files cannot take a run: Generate is off and `gatedText` says why
        BE_REFLECT_FIELD bool gated = false;
        BE_REFLECT_FIELD String gatedText;
        BE_REFLECT_FIELD String generateTip;
        /// Where a run that is not yet in work waits
        BE_REFLECT_FIELD String queuedText;
        /// Of a run on "My GPU machine": what holds it up or what the server says of it, else what to know of how it ended
        BE_REFLECT_FIELD String noteText;
        BE_REFLECT_FIELD bool hasNote = false;
        BE_REFLECT_FIELD String requestError;
        BE_REFLECT_FIELD bool hasRequestError = false;
        BE_REFLECT_FIELD ArtGenRunState state = ArtGenRunState::Idle;
        /// The run is the last job of a set: its variants are judged on the Set tab
        BE_REFLECT_FIELD bool isSetJob = false;
        BE_REFLECT_FIELD String setJobText;
        /// The images made of the count, the one in work counted by its steps
        BE_REFLECT_FIELD float progress = 0.0f;
        BE_REFLECT_FIELD String progressText;
        BE_REFLECT_FIELD String doneText;
        BE_REFLECT_FIELD String failedText;
        BE_REFLECT_FIELD String cancelledText;
        /// The variants are sounds: the sound list and its Accept instead of the grid
        BE_REFLECT_FIELD bool hasSounds = false;
        BE_REFLECT_FIELD bool hasModels = false;
        BE_REFLECT_FIELD bool hasImages = false;
        /// What the service reported of a paid run's money: the most it may cost, why an extra file was left out, what it cost
        BE_REFLECT_FIELD String estimateText;
        BE_REFLECT_FIELD bool hasEstimate = false;
        BE_REFLECT_FIELD String budgetText;
        BE_REFLECT_FIELD bool hasBudgetNote = false;
        BE_REFLECT_FIELD String spentText;
        BE_REFLECT_FIELD bool hasSpent = false;
    };

    /// What the next Generate may cost, shown for a paid preset (Provider/CLAUDE.md, "Price")
    struct ArtGenPriceView {
        BE_CLASS(ArtGenPriceView)

        BE_REFLECT_FIELD bool shown = false;
        BE_REFLECT_FIELD String text;
        /// What was spent today and the limits, or why that cannot be told
        BE_REFLECT_FIELD String spend;
        BE_REFLECT_FIELD bool hasSpend = false;
        BE_REFLECT_FIELD bool spendUnknown = false;
        /// Why the files asked do not fit what is left; Generate stays on, since the service is what refuses
        BE_REFLECT_FIELD String overText;
        BE_REFLECT_FIELD bool overLimit = false;
    };

    /// The Accept section of an image: the picked variant, what Accept would write of it, the sprite name and the answer
    struct ArtGenAcceptView {
        BE_CLASS(ArtGenAcceptView)

        BE_REFLECT_FIELD bool hasPick = false;
        BE_REFLECT_FIELD String seedText;
        /// The drawn box and the written size, or why Accept would refuse the picture
        BE_REFLECT_FIELD String summary;
        BE_REFLECT_FIELD PanelTextStyle summaryStyle = PanelTextStyle::Disabled;
        BE_REFLECT_FIELD bool hasSummary = false;
        /// The sprite (or, for a sound, the clip) name. It follows the subject of the run until the person types one of their own
        BE_REFLECT_FIELD String sprite;
        BE_REFLECT_FIELD bool spriteValid = false;
        /// A name is typed and is not valid
        BE_REFLECT_FIELD bool nameWarning = false;
        BE_REFLECT_FIELD bool haveNode = false;
        /// Cleared while no node is selected
        BE_REFLECT_FIELD bool useOnSelected = false;
        BE_REFLECT_FIELD String useOnSelectedTip;
        BE_REFLECT_FIELD String message;
        BE_REFLECT_FIELD PanelTextStyle messageStyle = PanelTextStyle::Success;
        BE_REFLECT_FIELD bool hasMessage = false;
        /// An image Accept succeeded and the preset makes images: Use as reference and Use as shape take the sprite
        BE_REFLECT_FIELD bool hasAccepted = false;
        /// What Accept of an image writes, with the path the acceptor builds
        BE_REFLECT_FIELD String note;
        /// What the app holds under `sprite` for the picked variant's kind, which Accept would replace; empty and false for a free name
        BE_REFLECT_FIELD String replacesText;
        BE_REFLECT_FIELD bool replaces = false;
    };

    /// What Accept does to a sound (`ArtGenSoundSettings`): a change stops the processed preview and drops it, since it is no longer what Accept writes
    struct ArtGenSoundView {
        BE_CLASS(ArtGenSoundView)

        BE_REFLECT_FIELD bool mono = true;
        BE_REFLECT_FIELD bool trim = true;
        /// Kept while `trim` is off; switching it on starts from the default
        BE_REFLECT_FIELD float trimDb = ArtGenSoundSettings::kDefaultTrimDb;
        BE_REFLECT_FIELD float fadeIn = ArtGenSoundSettings::kDefaultFadeInMs;
        BE_REFLECT_FIELD float fadeOut = ArtGenSoundSettings::kDefaultFadeOutMs;
        BE_REFLECT_FIELD bool normalise = true;
        BE_REFLECT_FIELD float peakDb = ArtGenSoundSettings::kDefaultPeakDb;
        /// 0: no limit
        BE_REFLECT_FIELD float maxSeconds = 0.0f;
        /// An index into `rates` (`ArtGenSoundSettings::kRates`)
        BE_REFLECT_FIELD int32_t rateIndex = 0;
        BE_REFLECT_FIELD Vector<String> rates;
    };

    /// The Accept section of a sound; the name field is the image's (`art.accept.sprite`), as are the node check and the message
    struct ArtGenSoundAcceptView {
        BE_CLASS(ArtGenSoundAcceptView)

        /// A sound variant is picked
        BE_REFLECT_FIELD bool hasPick = false;
        /// The picked sound is loaded: Listen as accepted can process it
        BE_REFLECT_FIELD bool canListen = false;
        BE_REFLECT_FIELD bool previewPlaying = false;
        /// The processed preview's length, rate and channels
        BE_REFLECT_FIELD String previewText;
        BE_REFLECT_FIELD bool hasPreview = false;
        BE_REFLECT_FIELD String previewError;
        BE_REFLECT_FIELD bool hasPreviewError = false;
        /// Accept writes over a clip path of the game instead of `assets/artgen/<name>.wav`
        BE_REFLECT_FIELD bool replaceClip = false;
        BE_REFLECT_FIELD String clipPath = "assets/sounds/";
        BE_REFLECT_FIELD bool clipValid = false;
        /// The name or the clip, whichever the target is, is valid
        BE_REFLECT_FIELD bool canAccept = false;
        BE_REFLECT_FIELD String useOnSelectedTip;
        /// What Accept writes: the clip path when replacing one
        BE_REFLECT_FIELD String acceptTip;
    };

    /// What `GeneratePanel.xml` binds to, as `art.<section>.<field>`
    struct ArtGenPanelView {
        BE_CLASS(ArtGenPanelView)

        BE_REFLECT_FIELD ArtGenServiceView service;
        BE_REFLECT_FIELD ArtGenGpuView gpu;
        BE_REFLECT_FIELD ArtGenSetupView setup;
        BE_REFLECT_FIELD ArtGenPresetView preset;
        BE_REFLECT_FIELD ArtGenPresetRefView presetRef;
        BE_REFLECT_FIELD ArtGenRefView ref;
        BE_REFLECT_FIELD ArtGenRunView run;
        BE_REFLECT_FIELD ArtGenPriceView price;
        BE_REFLECT_FIELD ArtGenAcceptView accept;
        BE_REFLECT_FIELD ArtGenSoundView sound;
        BE_REFLECT_FIELD ArtGenSoundAcceptView soundAccept;
    };

}  // namespace BECore
