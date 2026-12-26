#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIPlural.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/ConfigEditor/StagedChanges.h>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The text of a `UIStrings.xml` as a table of keys by languages, with the edits held until BuildText()
     *
     * No ImGui, no services, no file: the caller reads the text and writes the one BuildText() gives. A row or a language is
     * named by its index; DeleteKey() moves the rows after it. A cell (a key in a language) holds a plain text or plural
     * forms (`UIStrings`), and a key is plural once a cell of its row has a form. What is kept of the file: `CLAUDE.md` of
     * this folder, "The document".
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

        /**
         * @brief The text with the edits: without @p form the plain one, with it that plural form; nothing for a missing translation
         *
         * A cell with forms has no plain text, and the `other` form of a cell without them is its plain text. Valid until the
         * next edit or Load().
         */
        [[nodiscard]] Optional<StringView> GetText(size_t row, size_t language, Optional<UIPluralCategory> form = std::nullopt) const;

        /**
         * @brief Sets the text of a cell or one of its forms, a missing one too. The text the file has is no edit
         *
         * In a plural row no @p form means `other`. A plain text stays plain while only `other` is written; another form moves
         * it into `other`. A language whose plural rules are unknown gets `other` as a plain text.
         */
        void SetText(size_t row, size_t language, StringView text, Optional<UIPluralCategory> form = std::nullopt);

        /// The cell has a plain text or a form
        [[nodiscard]] bool HasString(size_t row, size_t language) const;

        /// A cell of the row has a plural form
        [[nodiscard]] bool IsPlural(size_t row) const;

        /// The forms the cell has
        [[nodiscard]] UIPlural::Categories GetForms(size_t row, size_t language) const;

        /// The forms a cell of a plural row takes: those the rules of its language can give and those it has, `other` among them
        [[nodiscard]] UIPlural::Categories GetCellForms(size_t row, size_t language) const;

        /// The forms some cell of the row takes
        [[nodiscard]] UIPlural::Categories GetRowForms(size_t row) const;

        /**
         * @brief Makes a plain key plural: each plain text becomes the form `other`
         *
         * A language whose plural rules are unknown keeps its text. With no text to move, a language with rules (the default
         * one when it has them) gets an empty `other`. Refused: a key that is plural, and a table with no language with rules.
         */
        bool MakePlural(size_t row, String& error);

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

        /// Some language has no text for the key (an empty text is one), or lacks a form of a plural key (`UIStringGaps.h`)
        [[nodiscard]] bool IsMissing(size_t row) const;

        /// The languages that have the key do not name the same set of `{name}` placeholders, taken over all forms of a language
        [[nodiscard]] bool PlaceholdersDiffer(size_t row) const;

        /// @p search is part of the key or of a text or form, ASCII letters in either case; an empty one matches every row
        [[nodiscard]] bool Matches(size_t row, StringView search) const;

        /**
         * @brief The loaded text with the edits: the same bytes when there is none
         *
         * @return false, @p out untouched and @p error set when the edits cannot be written (a control character in a text)
         */
        bool BuildText(String& out, String& error) const;

    private:
        /// The attributes of a `<string>` that hold a value: `text`, then the form of each UIPluralCategory
        static constexpr size_t kTextIndex = 0;
        static constexpr size_t kValueCount = 1 + EnumUtils<UIPluralCategory>::Count();

        using Values = Array<Optional<String>, kValueCount>;

        /// A `<string>` element of the file and the keys of its attributes in StagedChanges
        struct FileString {
            pugi::xml_node element;
            Array<String, kValueCount> valueKeys;
            String keyKey;
            bool textMoved = false;  ///< the `text` went into `other`: the save removes the attribute
        };

        /// One key in one language
        struct Cell {
            Vector<FileString> copies;  ///< every element of the file with the key, in its order
            Optional<Values> added;     ///< the values of a new element, when the file has none
        };

        struct Row {
            String key;
            String fileKey;
            Vector<Cell> cells;  ///< by language
        };

        [[nodiscard]] static constexpr size_t FormIndex(UIPluralCategory category) {
            return 1 + static_cast<size_t>(category);
        }
        /// The name of the attribute, NUL-terminated as pugixml takes it
        [[nodiscard]] static const char* AttributeName(size_t index);

        /// The copy a reader of the file takes: the first that has a text or a form, else the first
        [[nodiscard]] static size_t ShownIndex(const Cell& cell);

        /// The value of one attribute of the cell with the edits
        [[nodiscard]] Optional<StringView> Read(const Cell& cell, size_t index) const;
        [[nodiscard]] UIPlural::Categories FormsOf(const Cell& cell) const;
        /// What the cell shows, the forms when it has any, else the plain text, until @p visit answers true
        [[nodiscard]] bool AnyText(const Cell& cell, FunctionRef<bool(StringView)> visit) const;
        void Write(Cell& cell, size_t index, StringView value);
        /// Turns the plain text of the cell into its `other` form
        void MoveTextToOther(Cell& cell);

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
