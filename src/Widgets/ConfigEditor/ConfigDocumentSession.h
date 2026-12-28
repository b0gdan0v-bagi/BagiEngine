#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <EASTL/utility.h>
#include <Widgets/ConfigEditor/ConfigEditCommands.h>
#include <Widgets/ConfigEditor/ReflectedConfigDocument.h>
#include <Widgets/ConfigEditor/StagedChanges.h>
#include <cstdint>
#include <pugixml.hpp>

namespace BECore {

    class ConfigManager;
    class XmlNode;

    /**
     * @brief The edit state of one config: its document, the history of its steps and the rules of Save, Reload and discard
     *
     * The config is edited as reflected objects (`ReflectedConfigDocument`) when it opens as them, and as texts staged over its XML (`StagedChanges`)
     * otherwise, never both. Both hold node handles into the config's DOM, so whoever keeps a session calls `Reset` as soon as that DOM is replaced
     * (`ConfigDocumentStore` does). The session keeps one `CommandHistory` for its life and clears it instead of replacing it, so a list keyed on its
     * version follows a reset.
     */
    class ConfigDocumentSession {
    public:
        /// Takes the key (of `StagedChanges`) of a text value that a step changed
        using TextChanged = FunctionRef<void(StringView key)>;

        /// Opens the config @p name of @p manager as a type of @p registry, of @p roots for a document of a content root, or of @p editable; all outlive
        /// the session
        ConfigDocumentSession(ConfigManager& manager, PoolString name, const ContentCookRegistry& registry = ContentCookRegistry::GetInstance(),
                              const ContentRootRegistry& roots = ContentRootRegistry::GetInstance(), const EditableConfigRegistry& editable = EditableConfigRegistry::GetInstance());
        // The document records into the session's history by its address
        ConfigDocumentSession(const ConfigDocumentSession&) = delete;
        ConfigDocumentSession& operator=(const ConfigDocumentSession&) = delete;

        [[nodiscard]] PoolString GetName() const {
            return _name;
        }

        /// The config as objects, or null while it is edited as text; replaced whenever the config is opened anew (`GetOpenCount`)
        [[nodiscard]] ReflectedConfigDocument* GetDocument() {
            return _document ? &*_document : nullptr;
        }

        /// Why the config is edited as text; empty while it is edited as objects
        [[nodiscard]] const String& GetTextModeNote() const {
            return _textModeNote;
        }

        /// Why no save writes the config: tools/tables generated it. Empty for any other; names the sheets
        [[nodiscard]] const String& GetGeneratedNote() const {
            return _generatedNote;
        }

        /// The document element of the config as the manager holds it now; invalid for a config it does not hold as XML
        [[nodiscard]] XmlNode GetXmlRoot() const;

        /// The unsaved edits of a config edited as text: `StageText` and the steps stage into it
        [[nodiscard]] StagedChanges& GetStagedChanges() {
            return _staged;
        }

        [[nodiscard]] CommandHistory& GetHistory() {
            return _history;
        }

        [[nodiscard]] const CommandHistory& GetHistory() const {
            return _history;
        }

        /// Whether there are edits a Save would write
        [[nodiscard]] bool HasUnsavedEdits() const;

        /// Moves each time the config is opened anew: whatever was made of the document before is stale then. Never zero, and no other session answers the
        /// same, so a view that keeps it needs no pointer to know that it sees another one
        [[nodiscard]] uint32_t GetOpenCount() const {
            return _openCount;
        }

        /// Whether a change of the config under the editor dropped edits that nobody was told about yet; a Save and a Reload end it
        [[nodiscard]] bool ShowsChangedOnDiskNotice() const {
            return _showChangedOnDisk;
        }

        void SetChangedOnDiskNotice(bool shown) {
            _showChangedOnDisk = shown;
        }

        /// Whether the file changed on disk and could not be read, so the document is stale and a save is refused; a later read of it and a save over it end it
        [[nodiscard]] bool ShowsReloadFailedNotice() const {
            return _showReloadFailed;
        }

        void SetReloadFailedNotice(bool shown) {
            _showReloadFailed = shown;
        }

        /// Whether the edits still wait after a save refused because the file changed on disk, which `SaveOverDisk` gets past; a later save and `Reset` end it
        [[nodiscard]] bool OffersSaveOverDisk() const {
            return _offersSaveOverDisk && HasUnsavedEdits();
        }

        /// While `Save` or `Reload` runs: a change of the config announced then is the session's own, and its document stays good
        [[nodiscard]] bool IsMakingOwnChange() const {
            return _makingOwnChange;
        }

        /// A change under the editor dropped unsaved edits. `Reset` keeps the mark, so that the writer of the edits still hears of it
        void NoteLostEdits() {
            _lostEdits = true;
        }

        /// Whether edits were dropped since the last `Reload` or the last call, for the one who tells their writer
        [[nodiscard]] bool TakeLostEdits() {
            return eastl::exchange(_lostEdits, false);
        }

        /// Drops the unsaved edits and the steps, and opens the config as the manager holds it now
        void Reset();

        /**
         * @brief Reads the file again, then `Reset`
         *
         * A file that cannot be read or parsed keeps the edits, the steps and the loaded XML, with the notice of a failed reload and an error toast. A
         * deleted file that no failed save waits for is the exception: the session is reset over the loaded XML, with the same notice and toast.
         * @return Whether the session was reset
         */
        bool Reload();

        /// Whether the type of the objects has a check (`ConfigCheck`, `EditableConfigRegistry`), which `Save` and `content_validate` run
        [[nodiscard]] bool HasCheck() const;

        /// The reasons that check gives for the objects as they are now; empty when it finds none, and for a config edited as text
        [[nodiscard]] Vector<String> RunCheck() const;

        /**
         * @brief Writes the edits into the config and saves its file, asking for an error toast when it cannot
         *
         * The check of the document's type runs first, then the comparison with the disk (`ConfigManager::CheckSave`): a refusal of either writes nothing,
         * leaves the loaded XML as it was and keeps the edits and the steps (`GetSaveRefusal`). The steps stay after
         * a save, so a saved edit can be taken back; a text config that opens as objects after the save loses them. After a save that cannot write the
         * file the config is unsaved until one succeeds.
         * @return false when the file was not written
         */
        bool Save();

        /// `Save` that writes whatever the file holds now, for a person or a client who chose to drop the change on disk; the check of the type still runs
        bool SaveOverDisk();

        /// The reasons the last `Save` was refused for; empty after a save that wrote, after any step since the refusal and after `Reset`
        [[nodiscard]] const Vector<String>& GetSaveRefusal() const;

        /// The refusal as one line for a toast or an error: the first reasons, each cut short, since a reason may carry text of a file or a client
        [[nodiscard]] String DescribeSaveRefusal() const;

        /**
         * @brief Takes a value of a config edited as text, as one step
         *
         * A value equal to the file's is no staged edit, and the value the field shows already is no step. Nothing for a config edited as objects, or an
         * address that names nothing in it.
         */
        void StageText(const ConfigTextAddress& address, StringView value);

        /// Takes back the last step; `NothingToDo` without one
        EditResult Undo(TextChanged textChanged);
        EditResult Redo(TextChanged textChanged);
        /// Undoes or redoes up to @p position of the history (`CommandHistory::JumpTo`)
        EditResult JumpTo(size_t position, TextChanged textChanged);

    private:
        /// One value of the config's XML, as an address of a text edit finds it
        struct TextValue {
            String key;  ///< Of `StagedChanges`
            pugi::xml_attribute attribute;
            pugi::xml_node text;  ///< For a text node, with `attribute` empty
        };

        void Open();
        /// `Save` and, with @p overDisk, `SaveOverDisk`
        bool Write(bool overDisk);
        [[nodiscard]] const ConfigCheckFunction* FindCheck() const;
        [[nodiscard]] Optional<TextValue> FindTextValue(const ConfigTextAddress& address) const;
        /// Makes @p value what a Save writes there: staged, or nothing staged when the file holds it
        void Stage(const TextValue& at, StringView value);
        [[nodiscard]] bool ApplyEdit(const ConfigEditCommand& command, EditSide side, TextChanged textChanged);
        [[nodiscard]] bool ApplyText(const ConfigTextCommand& command, EditSide side, TextChanged textChanged);

        ConfigManager& _manager;
        const ContentCookRegistry& _registry;
        const ContentRootRegistry& _roots;
        const EditableConfigRegistry& _editable;
        PoolString _name;
        StagedChanges _staged;
        CommandHistory _history;                      // of the one mode the config is edited in
        Optional<ReflectedConfigDocument> _document;  // holds node handles into the config's XML
        String _textModeNote;
        String _generatedNote;
        Vector<String> _saveRefusal;
        uint64_t _refusalVersion = 0;  // of `_history` when `_saveRefusal` was made: a step moves it
        uint32_t _openCount = 0;
        bool _unwritten = false;  // a save put the edits into the XML and could not write the file
        bool _makingOwnChange = false;
        bool _showChangedOnDisk = false;
        bool _showReloadFailed = false;
        bool _offersSaveOverDisk = false;
        bool _lostEdits = false;
    };

}  // namespace BECore
