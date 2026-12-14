#pragma once

#include <BECore/Math/Color.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIColor.h>
#include <BECore/UI/UIContrast.h>
#include <BECore/UI/UIKeyedTables.h>
#include <cstdint>

namespace BECore {

    /// What a token that no theme defines is drawn in, so a typo shows in the window and never as an invisible element
    inline constexpr Color kMissingTokenColor{255, 0, 255, 255};

    /// A text token that has to stand out on a plate token, declared by a `<contrast>` element of the theme file: the roles are the same in every theme, the colours are not
    struct UIContrastPair {
        PoolString text;
        PoolString on;
        float minRatio = kWcagAa;  ///< the ratio WcagContrastRatio() has to reach; the file may leave `min` out
    };

    /**
     * @brief The colour themes of the in-game UI: themes, tokens and their colours. `CoreManager::GetUIThemes()`.
     *
     * A theme is a table of named colours (`primary`, `panel`, `text`); a colour attribute of a UI file refers to one with `color="@primary"`. The table holds every theme, one of
     * them is current, and SetTheme() switches it at run time like SetLanguage() of UIStrings does. Find() looks a token up in the current theme, else in the default theme (a
     * theme that leaves out a token the default has shows the default's colour), else finds nothing.
     *
     * A token name is `[A-Za-z][A-Za-z0-9_-]*`, so the same name is a CSS custom property name in the HTML front-end.
     *
     * The table is pure data apart from Initialize(), which reads the `ConfigManager` and logs the problems of the file, and Resolve(), which logs one warning per token that is in no theme. It is
     * loaded from `config/UIThemes.xml` by Initialize() (a game ships the file, the engine ships none), and the game picks the theme in code. Main thread only.
     *
     * ```xml
     * <UIThemes default="light">
     *   <theme id="light"><color name="primary" value="#33aa66"/></theme>
     *   <theme id="dark"><color name="primary" value="0,90,40,255"/></theme>
     *   <contrast text="text" on="primary" min="4.5"/>
     * </UIThemes>
     * ```
     * `value` is any text form of `UIText::ParseColor`. A `<contrast>` child of the root declares a pair for the checks and the editor (GetContrastPairs()); drawing never reads it.
     */
    class UIThemes {
    public:
        /// Reads `config/UIThemes.xml` through ConfigManager into the table and logs what LoadFromXml() complains about. A missing config is an empty table, with no log
        void Initialize();

        /// Whether @p token is a legal token name
        [[nodiscard]] static bool IsValidToken(StringView token);

        /**
         * @brief Sets the colour of @p token in @p theme. The first theme set is the default one until SetDefaultTheme() says otherwise
         * @return false and nothing changed when @p token is not a legal name or @p theme is empty. A value equal to the current one changes nothing (and keeps the version)
         */
        bool Set(PoolString theme, StringView token, const Color& color);

        /// The theme a token falls back to. Any id: a default with no colours is a table with no fallback
        void SetDefaultTheme(PoolString theme);
        [[nodiscard]] PoolString GetDefaultTheme() const {
            return _tables.GetDefault();
        }

        /// @return false and nothing changed when the theme has no colours. Until it is called the current theme is the default one
        bool SetTheme(PoolString theme);
        [[nodiscard]] PoolString GetTheme() const;

        /// The themes that have colours, in the order they were first set
        [[nodiscard]] const Vector<PoolString>& GetThemes() const {
            return _tables.GetIds();
        }
        [[nodiscard]] bool HasTheme(PoolString theme) const;

        /// The colour of @p token in the current theme, else in the default theme, else nothing. Records nothing
        [[nodiscard]] Optional<Color> Find(StringView token) const;
        [[nodiscard]] Optional<Color> Find(PoolString token) const;

        /**
         * @brief Writes into @p color the channels of its token: the colour of Find(), else kMissingTokenColor with the token recorded in GetMissing() and logged, once per token.
         *        A literal colour (an empty token) is left alone. The token stays, so the colour resolves again when the theme changes
         */
        void Resolve(UIColor& color);

        /// The tokens Resolve() did not find in any theme, once each, in the order they were asked for
        [[nodiscard]] const Vector<PoolString>& GetMissing() const {
            return _missing;
        }

        /// Every token any theme defines, in the order they were first set: what a theme has to define to be complete
        [[nodiscard]] const Vector<PoolString>& GetTokens() const {
            return _tokens;
        }
        /// Whether @p theme itself (not its fallback to the default) defines @p token
        [[nodiscard]] bool HasToken(PoolString theme, StringView token) const;

        /// Takes the colour of @p token out of @p theme, as the editor's undo of an added colour. @return false when the theme has no such colour. A token no theme defines any
        /// more leaves GetTokens(); a theme left with no colours stays in GetThemes(). The version grows when the colour Find() gives changed
        bool Remove(PoolString theme, StringView token);

        /// Takes @p theme out of the table with its colours, as the editor's undo of a theme it added. @return false for the default theme and for one with no table. A token no
        /// theme defines any more leaves GetTokens(); the default theme is current again when @p theme was; the version grows when the colours Find() gives changed
        bool RemoveTheme(PoolString theme);

        /// The pairs of the file's `<contrast>` elements, in file order
        [[nodiscard]] const Vector<UIContrastPair>& GetContrastPairs() const {
            return _pairs;
        }

        /// The WcagContrastRatio() of @p pair in @p theme: each colour is the theme's own, else the default theme's. Nothing when a token has no colour in either
        [[nodiscard]] Optional<float> GetContrast(PoolString theme, const UIContrastPair& pair) const;

        /// Drops every theme, the default and the current theme, the contrast pairs and the record of missing tokens. The version grows
        void Clear();

        /// Starts at 1, grows when a colour changes, the effective theme or the default theme changes, and on Clear(); never goes back. A colour that resolved at an older
        /// version resolves again; 0 is left for "never resolved"
        [[nodiscard]] uint64_t GetVersion() const {
            return _tables.GetVersion();
        }

        /**
         * @brief Adds the themes of a `<UIThemes>` node on top of what the table holds
         * @return the problems it found, as text for the log: a theme without an id, a colour without a name, with an illegal name or without a `value`, a `value` that is not a
         *         colour, a duplicate token in one theme (the first stays), a theme with no colours, a `default` that names no theme, an unknown element; a `<contrast>` without
         *         `text` or `on`, with an illegal token name, with a `min` that is not a number from 1 to 21, or one that repeats a pair (the pair is skipped, the first stays). The
         *         rest is loaded. Each problem is one line of at most `UIText::kMaxMessageBytes` (it repeats text of the file, which is cut). An empty node adds nothing
         */
        Vector<String> LoadFromXml(const XmlNode& node);

    private:
        /// Takes the tokens no theme defines any more out of _tokens
        void DropUndefinedTokens();

        /// Reads one `<contrast>`; the problem when it is skipped
        Optional<String> LoadContrastPair(const XmlNode& entry);

        UIKeyedTables<Color> _tables{1};
        Vector<PoolString> _tokens;
        Vector<PoolString> _missing;
        Vector<UIContrastPair> _pairs;
    };

}  // namespace BECore
