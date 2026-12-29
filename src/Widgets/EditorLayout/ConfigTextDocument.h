#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <expected>

namespace BECore {

    class ConfigManager;
    class FileSystem;

    /// What a config's file is against the text a panel's document was loaded from
    CORE_ENUM(ConfigTextState, uint8_t,
              Same,     ///< the loaded text
              Changed,  ///< another text the document takes, or any such text while none is loaded
              Broken)   ///< it cannot be read, or the document refuses it

    /// Whether a @p TDocument takes @p text; @p error says why not
    template <typename TDocument>
    [[nodiscard]] bool ParsesAs(StringView text, String& error) {
        TDocument probe;
        return probe.Load(text, error);
    }

    /**
     * @brief The XML file of one loaded config as a panel edits it: the panel's document patches the text that was read, and Save writes it whole
     *
     * So a Save goes only over the bytes that were loaded, and over no other editor's unsaved edits of the file. The panel keeps its document,
     * its view and the running table. It is a content file, not a user file (`UserFile.h`): nothing is moved aside.
     */
    class ConfigTextDocument {
    public:
        struct Description {
            PoolString config;
            /// The virtual path of the file
            StringView path;
            /// Why an app without the file has nothing to edit, the end of a sentence
            StringView withoutFile;
            /// The sentence of a cooked config
            StringView cooked;
            bool (*parses)(StringView text, String& error);
        };

        explicit ConfigTextDocument(const Description& description) : _description(description) {}

        /// They must outlive this object
        void SetServices(ConfigManager& configs, const FileSystem& files) {
            _configs = &configs;
            _files = &files;
        }

        /// Reads the file into @p document and keeps its text. On false @p error says why, no text is kept and the document may hold anything
        template <typename TDocument>
        [[nodiscard]] bool LoadInto(TDocument& document, String& error) {
            _loaded.reset();
            std::expected<String, String> text = Read();
            if (!text) {
                error = eastl::move(text.error());
                return false;
            }
            if (!document.Load(*text, error)) {
                return false;
            }
            _loaded = eastl::move(*text);
            return true;
        }

        /// The text the document was loaded from, empty when none is
        [[nodiscard]] StringView GetLoadedText() const {
            return _loaded ? StringView{*_loaded} : StringView{};
        }

        /// @p problem is a sentence, of `Broken` only
        [[nodiscard]] ConfigTextState Check(String& problem) const;
        /// What a panel says when its file turned `Broken` under unsaved edits
        [[nodiscard]] static String DescribeKeptEdits(StringView problem);

        /// Whether the file still holds the loaded text, so that a patch of it may be written; else a toast says why not
        [[nodiscard]] bool AllowsSave() const;
        /// The unsaved documents as other editors see them, this one's own row left out: the first row of a file wins and would hide theirs
        [[nodiscard]] Vector<EditorDocumentState> CollectOtherDocuments();
        [[nodiscard]] static bool IsUnsavedIn(const Vector<EditorDocumentState>& documents, StringView path);
        /// Writes @p text unless one of @p others has unsaved edits of the file; false with a toast when nothing is written
        [[nodiscard]] bool Save(StringView text, const Vector<EditorDocumentState>& others);
        /// Save() is at work: the change event of its write is not a change from elsewhere
        [[nodiscard]] bool IsSaving() const {
            return _saving;
        }

        /// The row of `editor_state`, while the panel's document holds something unsaved
        void AppendUnsaved(Vector<EditorDocumentState>& out, bool unsaved) const;

    private:
        /// The file's text, or the sentence why there is none
        [[nodiscard]] std::expected<String, String> Read() const;

        Description _description;
        ConfigManager* _configs = nullptr;
        const FileSystem* _files = nullptr;
        Optional<String> _loaded;
        bool _saving = false;
    };

}  // namespace BECore
