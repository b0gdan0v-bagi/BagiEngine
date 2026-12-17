#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIAmbient.h>
#include <BECore/UI/UIKeyedTables.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief The string table of the in-game UI: languages, keys and texts. `CoreManager::GetUIStrings()`.
     *
     * A text refers to a string with `{#key}`: `text="{#menu.start}"`, or mixed with variables, `"{#score.title}: {score}"`. Resolve() replaces every `{#key}` by the string of
     * the current language, else of the default language, else by the key itself (a missing translation shows in the window and is recorded in GetMissing(), never an empty
     * label). The result then goes through `UIVars::Expand`, so a translation may contain `{score}`; a string is not resolved again (no recursion). A label builds both steps into buffers that
     * keep their capacity (the scratch arena for the resolved text, the label's own `String` for the final one), so a text that changes every frame allocates nothing after the first long one. `{{`
     * and `}}` are left alone here: they are a literal brace for the variable step.
     *
     * The table is pure data apart from Initialize(), which reads the `ConfigManager` and logs the problems of the file. It is loaded from `config/UIStrings.xml` by Initialize() (a game ships the
     * file, the engine ships none), and the game picks the language in code with SetLanguage(). Main thread only.
     *
     * ```xml
     * <UIStrings default="en">
     *   <language id="en"><string key="menu.start" text="Start"/></language>
     *   <language id="ru"><string key="menu.start" text="Начать"/></language>
     * </UIStrings>
     * ```
     */
    class UIStrings {
    public:
        /// A key that was asked for in a language and found in neither it nor the default language
        struct MissingString {
            PoolString language;
            String key;
        };

        /// A `{#key}` of a text: the bytes [begin, end) and the key between its braces, a view into that text
        struct Reference {
            size_t begin = 0;
            size_t end = 0;
            StringView key;
        };

        /// Reads `config/UIStrings.xml` through ConfigManager into the table and logs what LoadFromXml() complains about. A missing config is an empty table, with no log
        void Initialize();

        /// A key is any text that is not empty and has no `}` (the end of a `{#key}` reference); what Set() and the file reader hold a key to
        [[nodiscard]] static bool IsValidKey(StringView key);

        /**
         * @brief Sets the text of @p key in @p language. The first language set is the default one until SetDefaultLanguage() says otherwise
         * @return false and nothing changed when @p key is empty or contains `}`, or @p language is empty. A value equal to the current one changes nothing (and keeps the version)
         */
        bool Set(PoolString language, StringView key, StringView text);

        /// Drops the string of @p key from @p language; the language stays listed even with no string left. Interns nothing
        /// @return false and nothing changed (the version too) when there is no such string
        bool Remove(PoolString language, StringView key);

        /// The language a key falls back to. Any id: a default with no strings is a table with no fallback
        void SetDefaultLanguage(PoolString language);
        [[nodiscard]] PoolString GetDefaultLanguage() const {
            return _tables.GetDefault();
        }

        /// @return false and nothing changed when the language has no strings. Until it is called the current language is the default one
        bool SetLanguage(PoolString language);
        [[nodiscard]] PoolString GetLanguage() const;

        /// The languages that got strings, in the order they were first set
        [[nodiscard]] const Vector<PoolString>& GetLanguages() const {
            return _tables.GetIds();
        }
        [[nodiscard]] bool HasLanguage(PoolString language) const;

        /// The text of @p key in the current language, else in the default language, else nothing. Does not record a miss
        [[nodiscard]] Optional<StringView> Find(StringView key) const;

        /// @p text with every `{#key}` replaced (see the class comment). A missing key becomes the key text and is recorded once per language and key. An unclosed `{#`, an
        /// empty `{#}` and a `{{#` stay as written
        [[nodiscard]] String Resolve(StringView text);

        /// The same into @p out (cleared first), a buffer of the caller's scratch arena (`ScratchScope`): the pipeline of a label builds its text without a heap temporary.
        /// @p text must not point into @p out. Include <BECore/Memory/ArenaAllocator.h> to declare an ArenaString
        void Resolve(StringView text, ArenaString& out);

        /**
         * @brief The first `{#key}` of @p text at or after @p from: the one grammar of a reference
         *
         * @p from is 0 or the `end` of the reference before, so that a `{{` is never entered in its middle (`{{#x}` is no reference).
         */
        [[nodiscard]] static Optional<Reference> FindReference(StringView text, size_t from = 0);

        /// True when Resolve() could change @p text: it has a reference
        [[nodiscard]] static bool HasReferences(StringView text) {
            return FindReference(text).has_value();
        }

        /// The keys Resolve() did not find, once per language and key, in the order they were asked for
        [[nodiscard]] const Vector<MissingString>& GetMissing() const {
            return _missing;
        }

        /// Drops every language, the default and the current language, and the record of missing keys. The version grows
        void Clear();

        /// Grows when a string changes, the effective language or the default language changes, and on Clear(); never goes back. A label that resolved its text at an older
        /// version resolves it again
        [[nodiscard]] uint64_t GetVersion() const {
            return _tables.GetVersion();
        }

        /// The effective and the default language as the `language` level of a `Context` (`UIAmbient`); kept in step with GetLanguage() and GetDefaultLanguage()
        [[nodiscard]] const UILanguageView& GetLanguageView() const {
            return _languageView;
        }

        /// The address of the counter behind GetVersion(), for `Context::Set` and `DerivedReads::AddSource`; valid as long as the table
        [[nodiscard]] const uint64_t* GetVersionCounter() const {
            return _tables.GetVersionCounter();
        }

        /**
         * @brief Adds the languages of a `<UIStrings>` node on top of what the table holds
         * @return the problems it found, as text for the log: a language without an id, a string without a key, with a key that has a `}`, or without a `text`, a duplicate key in
         *         one language (the first stays), a language with no strings, a `default` that names no language, an unknown element. The rest is loaded. Each problem is one line of at most
         * `UIText::kMaxMessageBytes` (it repeats text of the file, which is cut). An empty node adds nothing
         */
        Vector<String> LoadFromXml(const XmlNode& node);

    private:
        void RecordMissing(StringView key);
        template <typename TString>
        void ResolveInto(StringView text, TString& result);
        void SyncLanguageView();

        UIKeyedTables<String> _tables{0};
        Vector<MissingString> _missing;
        UILanguageView _languageView;
    };

}  // namespace BECore
