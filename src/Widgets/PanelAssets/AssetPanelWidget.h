#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/MoveOnlyFunction.h>
#include <BECore/Widgets/IWidget.h>
#include <BECore/Widgets/PanelAssets/PanelAssetHolder.h>
#include <BECore/Widgets/PanelAssets/PanelBinding.h>
#include <BECore/Widgets/PanelAssets/PanelBindingReader.h>
#include <BECore/Widgets/PanelAssets/PanelDataSources.h>
#include <Events/ConfigEvents.h>
#include <Widgets/EditorLayout/EditorCommands.h>
#include <Widgets/EditorLayout/EditorPanelRegistry.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <Widgets/EditorLayout/PanelShell/PanelCatalog.h>
#include <Widgets/Feedback/UIMotion.h>
#include <Widgets/PanelAssets/IPanelModel.h>
#include <Widgets/PanelAssets/PanelBars.h>
#include <Widgets/PanelAssets/PanelControl.h>
#include <Widgets/PanelAssets/PanelInterpreter.h>

namespace BECore {

    class ConfigManager;
    class AppEditorTools;

    /**
     * @brief The editor panel of one panel asset (`<widget type="AssetPanelWidget" asset="FileChangesPanel"/>`): reads the file, hosts its models, draws it
     *
     * `asset` is the config name (the file stem under `config/panels`). The widget keeps the last asset that read with no issue and draws it; a file
     * with issues, or one that could not be read again, shows a banner above it (`PanelAssetHolder`), and a first load that failed shows the banner alone.
     * The window is `<title>###<asset id>`, so a saved layout and the control API's lookup by name find it by the asset's id. With `titleBind` the title is
     * the bound text, made again in `Update` only when the text differs from the last one; an unreadable text leaves the asset's `title`.
     *
     * **Models.** Each `<source>` with a `model` is one `IPanelModel` made by `CreatePanelModel` and registered in the widget's own `PanelDataSources` (the
     * global one stands behind it), so two panels may both name a source `files`. A reload keeps the instance of a source whose name and model did not change.
     * While the panel is closed nothing is drawn and no command reaches a model (the open command apart), as with the panels it replaces. The models are
     * told every change of the open flag (`IPanelModel::OnOpenChanged`), the focus arriving at the window (`OnFocusGained`) and the end of each drawn frame (`EndUpdate`).
     *
     * A change of the asset's config is only noted by the event and applied at the next `Update` or at the end of the command being run: the event can
     * come from inside a model's own command (applying the panel's file), and a reload may drop that very model.
     *
     * **Fade.** A `Docked` or `Floating` window fades in when it is opened and out when it is closed; one that is open when the widget first reads its
     * asset is opaque at once. While it fades out the panel counts as closed (no command, no `Update`, the models already told) and the window is
     * still begun, with no input and an empty body. `SetOpen` (a workspace switch) skips the fade.
     *
     * **Window kinds** (`PanelAsset::window`). `Docked` is an ordinary window. `Floating` is `ImGuiWindowFlags_NoDocking`. `Dialogs` is always open (the open flag is forced true every
     * `Update`, and the asset's `command`, when it has one, does not toggle it): the host is a one-pixel window that draws nothing and takes no input, with no close button, so the only
     * thing seen of it is the modals of its popups. A banner of a reload that failed is therefore not visible on a `Dialogs` host; the last good asset keeps working.
     *
     * `Bar` is no window at all: `Update` runs the models and keeps the asset registered in `PanelBarsRegistry` under the config name, and the C++ window that holds the
     * bar calls `PanelBarsRegistry::Draw(<asset name>)`, which is `DrawBar` here. The open flag is forced true and the asset's `command` is ignored, as for `Dialogs`. The
     * models' `EndUpdate` comes at the end of `DrawBar`, or in the next `Update` when nobody drew the bar in between. A bad reload shows as one error line above the bar.
     * The widget must be listed before the window that draws it in `WidgetsConfig.xml`, so the models update before the draw.
     *
     * **Game commands.** A command a button, a menu item or a field names may be a row of the editor's table or, while a game is active, a command that game registered
     * (`AppEditorTools::AddCommand`, `<prefix>.<name>`); the load checks it against the registry of that moment, so the asset is loaded again when the registry's version moves.
     * With no game active (the registry is empty while the scenes are edited) such a name is an `unknown command` issue, and the asset turns valid when a game that registers it starts. The asset's
     * own `command` stays an editor row.
     *
     * **Document commands.** A name may also be `<kind>.<name>` of an app's document kind (`AppDocuments`), which is there whether an app is active or not.
     *
     * **Not offered.** An asset whose `command` the editor's host does not offer (`EditorHost.h`) is a panel the host cannot run: it stays closed, makes no model and no
     * window, and its command does nothing.
     *
     * **Control.** An offered asset that read with no issue once joins `PanelControlRegistry` (`IPanelControl`) for the widget's life, with the commands it names made
     * again at every reload; a panel the host does not offer never joins. A fading-out window counts as closed there, a `Bar` and a `Dialogs` host as open.
     *
     * A click is emitted as `EditorCommandEvent` after the window is closed, never inside the walk (`PanelInterpreter`). Editor only.
     */
    class AssetPanelWidget : public IWidget, public IPanelBar, public IEditorPanel, public IPanelControl {
        BE_CLASS(AssetPanelWidget)
    public:
        AssetPanelWidget() = default;
        /// Tells the models of an open panel that it closed, so a mode switch leaves none of them with global state on
        ~AssetPanelWidget() override;

        bool Initialize(IDeserializer& deserializer) override;
        /// What `Initialize` does, for a widget that makes this one itself: the subscriptions and the first load of the asset
        void Connect();
        void Update() override;
        void Draw() override;

        /// `IPanelBar`: the bar of a `Bar` asset, drawn into the window the caller has begun
        void DrawBar() override;

        /// The config manager the asset is read from; the one of `CoreManager` unless a test sets another. It must outlive the widget
        void SetConfigManager(const ConfigManager& configs);

        /// Names the config to read, as the `asset` attribute does; call before `Initialize`
        void SetAsset(StringView name);

        /// Makes this a panel another widget hosts: no workspace keeps it (SetKeptByWorkspaces apart), and @p onFocus hears the focus arriving at its window.
        /// Call before `Connect`
        void SetHosted(MoveOnlyFunction<void()> onFocus);

        /// Has the workspaces keep a hosted panel after all, because one of them names it
        void SetKeptByWorkspaces() {
            _keptByWorkspaces = true;
        }

        [[nodiscard]] bool IsKeptByWorkspaces() const override {
            return _keptByWorkspaces || !_onHostedFocus;
        }

        [[nodiscard]] bool IsOpen() const override {
            return _open;
        }

        void SetOpen(bool open) override;

        /// What `Begin` gets: the title and `###<asset id>`. The window's own `Name` keeps the first one in a floating window, so a test reads it here
        [[nodiscard]] const String& GetWindowTitle() const {
            return _windowTitle;
        }

        [[nodiscard]] const PanelAssetHolder& GetHolder() const {
            return _holder;
        }

        [[nodiscard]] const String& GetPanelId() const override {
            return _asset;
        }

        [[nodiscard]] const String& GetPanelTitle() const override {
            return _titleText;
        }

        [[nodiscard]] PanelWindowKind GetWindowKind() const override {
            return _windowKind;
        }

        [[nodiscard]] bool IsPanelOpen() const override {
            return _open || _windowKind == PanelWindowKind::Dialogs || _windowKind == PanelWindowKind::Bar;
        }

        [[nodiscard]] const String& GetOpenCommand() const override {
            return _openCommand;
        }

        [[nodiscard]] Span<const String> GetPanelCommands() const override {
            return {_commands.data(), _commands.size()};
        }

        void OnOutsideWrite(StringView bind) override {
            _interpreter.NoteOutsideWrite(bind);
        }

        /// Null until the asset joined the control registry, like the other `IPanelControl` answers
        [[nodiscard]] const PanelAsset* GetPanelAsset() const override {
            return _controlHandle ? _holder.Current().Get() : nullptr;
        }

        [[nodiscard]] const PanelDataSources& GetPanelSources() const override {
            return _sources;
        }

    private:
        /// A model and the registration of its object; the handle is declared last so it unregisters before the model dies
        struct ModelEntry {
            String name;
            String modelName;
            IntrusivePtr<IPanelModel> model;
            PanelSourceHandle handle;
        };

        void OnCommand(const EditorCommandEvent& event);
        void OnConfigChanged(const ConfigEvents::ConfigChangedEvent& event);
        void OnReloadFailed(const ConfigEvents::ConfigReloadFailedEvent& event);

        bool RunModelCommand(StringView id, StringView argument) const;
        void ApplyPendingReload();
        void LoadAsset();
        void OnAssetChanged();
        void SyncModels();
        void NotifyOpenChanged();
        /// Between `Begin` and `End` of the open window: tells the models when the focus has arrived at it
        void NotifyFocus();
        void DrawBanner() const;
        void DrawBarBanner() const;
        /// A frame of a closed window that has not faded out yet; nothing once it has
        void DrawFadingOut();
        void EmitClick();
        /// Keeps the registration of a `Bar` asset and drops it when a reload made the asset another kind
        void SyncBarRegistration(bool bar);
        /// Keeps a `Docked` asset, and no other kind, in EditorPanelRegistry under the asset's id
        void SyncPanelRegistration(const PanelAsset& asset);
        /// Lists the panel in PanelCatalog with what @p asset says of its tab, or takes it out; a reload lists it again
        void SyncCatalogRegistration(const PanelAsset& asset);
        /// Joins `PanelControlRegistry` and takes the kind, the open command and the command list from @p asset; a reload makes them again
        void SyncControlRegistration(const PanelAsset& asset);
        /// The `EndUpdate` of a bar frame whose `Update` ran, once
        void EndBarFrame();
        void SyncTitle();
        [[nodiscard]] const ConfigManager& Configs() const;
        [[nodiscard]] const AppEditorTools* AppTools() const;
        /// 0 without a registry
        [[nodiscard]] uint64_t RegistryVersion() const;
        /// The load's predicate: an editor command, a command of a document kind, or, while a game is active, one of its registered commands
        bool IsKnownCommand(StringView name);

        BE_REFLECT_FIELD String _asset;
        MoveOnlyFunction<void()> _onHostedFocus;  // empty while nobody hosts it
        bool _keptByWorkspaces = false;           // set for a hosted panel only
        PanelAssetHolder _holder;
        PanelInterpreter _interpreter;
        PanelDataSources _sources;
        PanelDrawResult _result;
        Vector<ModelEntry> _models;
        const ConfigManager* _configs = nullptr;
        /// The last load found a command name that is no row of the editor's table, so the registry's moves can change its verdict
        bool _namesAppCommand = false;
        uint64_t _seenRegistryVersion = 0;
        String _windowTitle;
        /// The id the Phone layout knows the window by: the asset's `id`, for a broken first load the name of the file
        PoolString _pageId;
        /// The text the title was last made from (the asset's `title` or the bound one)
        String _titleText;
        String _titleScratch;
        PanelBinding _titleBinding;
        PanelBindingReader _titleReader;
        bool _hasTitleBinding = false;
        /// False when the editor's host does not offer the asset's `command`
        bool _offered = true;
        Fade _fade;
        FocusArrival _focusArrival;
        /// The size of what the open window drew last, which the empty body of a fading one keeps
        float _contentWidth = 0.0f;
        float _contentHeight = 0.0f;
        uint32_t _preparedVersion = 0;
        bool _open = false;
        bool _openDecided = false;
        /// The open flag the models were last told
        bool _notifiedOpen = false;
        bool _reloadPending = false;
        /// A reload failure told while a reload is pending: shown after that load, which clears the failure
        bool _failurePending = false;
        String _pendingFailure;
        /// An `Update` of a `Bar` asset ran and its `EndUpdate` is still owed
        bool _barFrameOpen = false;
        /// The id the panel is registered under in EditorPanelRegistry
        String _panelId;
        /// What `IPanelControl` answers, taken from the last asset that read with no issue
        PanelWindowKind _windowKind = PanelWindowKind::Docked;
        String _openCommand;
        Vector<String> _commands;
        /// Declared last, as the next ones: they unregister before the members the bar, the panel and the control registry read are gone
        PanelBarHandle _barHandle;
        EditorPanelHandle _panelHandle;
        PanelCatalogHandle _catalogHandle;
        PanelControlHandle _controlHandle;
    };

}  // namespace BECore
