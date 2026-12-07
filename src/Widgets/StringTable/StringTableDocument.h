#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <Widgets/ConfigEditor/StagedChanges.h>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The text of a `UIStrings.xml` as a table of keys by languages, with the edits held until BuildText()
     *
     * No ImGui, no services, no file: the caller reads the text and writes the one BuildText() gives. A row or a language is
     * named by its index; DeleteKey() moves the rows after it. What is kept of the file: `CLAUDE.md` of this folder,
     * "The document".
     */
    class StringTableDocument {
    public:
        /// A key of the file that BuildText() writes under another name. The renames of GetRenames() hold at once, not one
        /// after another: two keys may have swapped their names
        struct Rename {
            String from;
            String to;
        };

        /// Takes @p text and drops every edit. A text that does not parse or whose root is not `UIStrings` leaves the table empty
        bool Load(StringView text, String& error);

        /// The ids of the `<language>` elements in the order of the file, one with no string too
        [[nodiscard]] const Vector<PoolString>& GetLanguages() const {
            return _languageIds;
        }

        /// The index in GetLanguages() of the `default` of the file, the first language when it names none of them
        [[nodiscard]] size_t GetDefaultLanguage() const {
            return _defaultLanguage;
        }

        /// The keys of the default language in its file order, then those only other languages have, then the added ones
        [[nodiscard]] size_t GetRowCount() const {
            return _rows.size();
        }
        [[nodiscard]] StringView GetKey(size_t row) const;
        /// The key the file has for the row, which a rename does not change; empty for an added key
        [[nodiscard]] StringView GetFileKey(size_t row) const;
        [[nodiscard]] Optional<size_t> FindRow(StringView key) const;

        /// The text with the edits; nothing for a missing translation. Valid until the next edit or Load()
        [[nodiscard]] Optional<StringView> GetText(size_t row, size_t language) const;

        /// Sets the text of a cell, a missing one too. The text the file has is no edit
        void SetText(size_t row, size_t language, StringView text);

        /// Appends @p key with an empty text in the default language. Refused: a key that is not `[A-Za-z0-9_.-]+` or is in
        /// the table, and a file with no language
        bool AddKey(StringView key, String& error);

        /// Renames the key in every language. Refused like AddKey(), except that the file's key of the row is taken back
        /// whatever its characters
        bool RenameKey(size_t row, StringView key, String& error);

        /// Drops the key from every language
        void DeleteKey(size_t row);

        [[nodiscard]] bool IsDirty() const;
        [[nodiscard]] Vector<Rename> GetRenames() const;

        /// Some language has no text for the key; an empty text is one
        [[nodiscard]] bool IsMissing(size_t row) const;

        /// The languages that have the key do not name the same set of `{name}` placeholders
        [[nodiscard]] bool PlaceholdersDiffer(size_t row) const;

        /// @p search is part of the key or of a text, ASCII letters in either case; an empty one matches every row
        [[nodiscard]] bool Matches(size_t row, StringView search) const;

        /**
         * @brief The loaded text with the edits: the same bytes when there is none
         *
         * @return false, @p out untouched and @p error set when the edits cannot be written (a control character in a text)
         */
        bool BuildText(String& out, String& error) const;

    private:
        /// A `<string>` element of the file and the keys of its attributes in StagedChanges
        struct FileString {
            pugi::xml_node element;
            String textKey;
            String keyKey;
        };

        /// One key in one language
        struct Cell {
            Vector<FileString> copies;  ///< every element of the file with the key, in its order
            Optional<String> added;     ///< the text of a new element, when the file has none
        };

        struct Row {
            String key;
            String fileKey;
            Vector<Cell> cells;  ///< by language
        };

        /// The copy a reader of the file takes: the first that has a text, else the first
        [[nodiscard]] static const FileString& Shown(const Cell& cell);

        void Reset();
        void ReadLanguage(size_t language, HashMap<String, size_t>& rowsByKey);
        /// Whether a row may take @p key; @p anyCharacters is for a key the file already had
        bool CheckNewKey(StringView key, bool anyCharacters, String& error) const;

        String _text;
        pugi::xml_document _document;
        Vector<PoolString> _languageIds;
        /// By language: the `<language>` elements of the id with their paths (a file may split one language)
        Vector<Vector<Pair<pugi::xml_node, String>>> _languageElements;
        size_t _defaultLanguage = 0;
        Vector<Row> _rows;
        StagedChanges _staged;
        Vector<pugi::xml_node> _removed;
        size_t _addedCount = 0;
    };

}  // namespace BECore
