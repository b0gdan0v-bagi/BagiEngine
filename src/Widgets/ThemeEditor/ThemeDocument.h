#pragma once

#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIThemes.h>
#include <Widgets/ConfigEditor/StagedChanges.h>
#include <pugixml.hpp>

namespace BECore {

    /**
     * @brief The text of a `UIThemes.xml` as themes of colours by token, with the edits held until BuildText()
     *
     * No ImGui, no services, no file: the caller reads the text and writes the one BuildText() gives. What is kept of the file:
     * `CLAUDE.md` of this folder, "The document".
     */
    class ThemeDocument {
    public:
        /// Takes @p text and drops every edit. A text that does not parse or whose root is not `UIThemes` leaves the document empty
        bool Load(StringView text, String& error);

        /// The ids of the themes that have colours, in the order of the file, then the duplicated ones
        [[nodiscard]] const Vector<PoolString>& GetThemes() const {
            return _themeIds;
        }

        /// The theme the tokens fall back to: the `default` of the file when it names a theme, else the first one
        [[nodiscard]] PoolString GetDefaultTheme() const {
            return _defaultTheme;
        }

        /// Every token any theme has, in the order they first appear (what a complete theme defines)
        [[nodiscard]] const Vector<PoolString>& GetAllTokens() const {
            return _tokens;
        }

        /// The tokens @p theme itself defines, in its order
        [[nodiscard]] Vector<PoolString> GetTokens(PoolString theme) const;

        /// The colour @p theme itself defines for @p token
        [[nodiscard]] Optional<Color> GetOwnColor(PoolString theme, StringView token) const;

        /// GetOwnColor(), else the default theme's: what the running table shows
        [[nodiscard]] Optional<Color> GetColor(PoolString theme, StringView token) const;

        /**
         * @brief Sets the colour of @p token in @p theme
         *
         * A colour the theme lacks becomes a new element after the nearest earlier token (GetAllTokens() order) the theme has,
         * else first. An edited value keeps the text form of the old one; a new one is `r,g,b,a`.
         * @return false and nothing changed for a theme or a token the document does not have
         */
        bool SetColor(PoolString theme, StringView token, const Color& color);

        /// Adds a theme after the last one with the colours @p from defines now. Refused: an id that is not `[A-Za-z0-9_.-]+` or is
        /// in the document, a theme the document does not have
        bool DuplicateTheme(PoolString from, StringView newId, String& error);

        /// The file's `<contrast>` rows, which the editor never changes
        [[nodiscard]] const Vector<UIContrastPair>& GetPairs() const {
            return _pairs;
        }

        [[nodiscard]] bool IsDirty() const;

        /**
         * @brief The loaded text with the edits: the same bytes when there is none
         *
         * @return false, @p out untouched and @p error set when the edits cannot be written, or the result does not read back
         *         to the table of the document
         */
        bool BuildText(String& out, String& error) const;

    private:
        /// One `<color>` of a theme: of the file, or an added one (no element)
        struct Entry {
            PoolString name;
            pugi::xml_node element;
            String valueKey;  ///< the key in StagedChanges of the element's `value`
            Color color;
            String addedText;  ///< the `value` of an added entry
        };

        struct Theme {
            PoolString id;
            Vector<pugi::xml_node> elements;  ///< the `<theme>` elements of the id (a file may split one)
            Vector<Entry> entries;
            bool added = false;
        };

        void Reset();
        [[nodiscard]] const Theme* FindTheme(PoolString id) const;
        [[nodiscard]] Theme* FindTheme(PoolString id);
        [[nodiscard]] static const Entry* FindEntry(const Theme& theme, StringView token);
        [[nodiscard]] String CurrentText(const Entry& entry) const;
        /// The edits of the file's elements and the insertions of the added colours and themes (pass 1 of BuildText())
        bool Patch(String& out, String& error) const;
        /// Writes the colours of the added themes into the empty `<theme>` elements pass 1 made (pass 2)
        bool FillAddedThemes(String& text, String& error) const;
        /// Whether @p text read as `UIThemes.xml` gives the colours of the document
        bool ReadsBack(StringView text, String& error) const;

        String _text;
        pugi::xml_document _document;
        Vector<Theme> _themes;
        Vector<PoolString> _themeIds;
        PoolString _defaultTheme;
        Vector<PoolString> _tokens;
        Vector<UIContrastPair> _pairs;
        pugi::xml_node _lastThemeElement;
        StagedChanges _staged;
    };

}  // namespace BECore
