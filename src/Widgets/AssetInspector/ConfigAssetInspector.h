#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/AssetInspector/AssetInspector.h>
#include <Widgets/ConfigEditor/ConfigSessionView.h>
#include <Widgets/EditorLayout/EditorUndo.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    class AssetInspectorHost;
    class ConfigDocumentSession;
    class ConfigDocumentStore;
    class ConfigManager;

    /// `Main` is the inspector of a config asset; `Section` is the view under another inspector of the same file, which holds a session only from `Draw` to `Release`
    CORE_ENUM(ConfigAssetRole, uint8_t, Main, Section)

    /**
     * @brief The window of a config asset: the objects or the XML tree of the session the config editor's store keeps, with Save, Reload and undo
     *
     * It owns no edit: the session is the store's, found through `ConfigDocumentStoreRegistry` in each call, so the window, the detail of Files and `doc_*` share
     * one document, and a window that closes drops nothing. The rules: `Widgets/AssetInspector/CLAUDE.md`, "The config window".
     */
    class ConfigAssetInspector final : public IAssetInspector, public IUndoTarget {
    public:
        static constexpr auto kId = "configInspector"_intern;

        explicit ConfigAssetInspector(const AssetInspectorContext& context, ConfigAssetRole role = ConfigAssetRole::Main);
        ~ConfigAssetInspector() override;
        ConfigAssetInspector(const ConfigAssetInspector&) = delete;
        ConfigAssetInspector& operator=(const ConfigAssetInspector&) = delete;

        void Draw() override;

        /// Whether the file is a config this one edits now; a `Section` takes the sprite library's file, a `Main` refuses it
        [[nodiscard]] bool TakesConfig() const {
            return FindStore() != nullptr;
        }

        /// Whether the file is the sprite library's, which a `Main` refuses: in a detail it draws the sprites (`SpriteDetail.h`) and a section under
        /// them is how its fields are edited
        [[nodiscard]] bool RefusesLibrary() const;

        /// Gives back the undo target, the `config.save` claim and the session; a later `Draw` takes a session again
        void Release();

        /// Nothing is read here: a config follows its file by the config manager's hot reload, and a notice must drop no edit
        void OnFileChanged() override {}
        [[nodiscard]] bool HasUnsavedEdits() const override;
        void OnFocusGained() override;
        void OnHidden() override;
        /// `edit.undo`, `edit.redo`, `config.save` and `configEditor.saveOverDisk`, while the window is the undo target
        bool RunCommand(StringView id) override;
        [[nodiscard]] bool TakeFileWritten() override;

        [[nodiscard]] const CommandHistory& GetHistory() const override;
        [[nodiscard]] bool TakesSteps() const override {
            return FindSession() != nullptr;
        }
        EditResult JumpTo(size_t position) override;
        [[nodiscard]] StringView GetDocumentName() const override {
            return _config.ToStringView();
        }

        /// Why the file takes no edit here, as the window says it; empty while it does
        [[nodiscard]] StringView GetRefusal() const;

    private:
        /// The store the file is edited in, or null with `_refusal` saying why it is not. Looks for the config of the file only when the store or the
        /// number of configs moved
        ConfigDocumentStore* FindStore() const;
        /// The session of the file, or null while there is none
        [[nodiscard]] ConfigDocumentSession* FindSession() const;
        /// Sets `_config` to the config of @p manager that was loaded from the file, or `_refusal`
        void FindConfig(const ConfigManager& manager) const;
        /// The buttons, the unsaved mark and the lines above the document; @p save, @p saveOver and @p reload are set by a click
        void DrawActions(const ConfigDocumentSession& session, bool& save, bool& saveOver, bool& reload) const;
        /// The question of a Reload that would drop edits; @p discard is set by its answer
        void DrawReloadQuestion(const ConfigDocumentSession& session, bool& discard) const;
        void Save();
        void SaveOverDisk();
        void Reload();
        void GiveBackUndoTarget();

        AssetInspectorHost& _host;
        PoolString _path;
        ConfigAssetRole _role;
        bool _detail;
        String _reloadPopup;  // the title of the popup, its id the path's
        ConfigSessionView _view;
        CommandHistory _noHistory;  // what `GetHistory` answers with no session
        mutable PoolString _config;
        mutable StringView _refusal;
        mutable bool _library = false;  // a `Main` of the sprite library's file, which the sprite detail edits in place of the config
        mutable size_t _configCount = 0;
        mutable uint32_t _epoch = 0;  // of the store `_config` was found in; 0: to be found
        bool _written = false;
        bool _drewRefusal = false;  // the last Draw() had no config to edit
    };

}  // namespace BECore
