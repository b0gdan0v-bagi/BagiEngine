#include <BECore/UI/UIStrings.h>
#include <BECore/UI/UIThemes.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzTargets.h>
#include <map>
#include <set>

namespace BECore::Fuzz {

    namespace {

        /// What a complaint of a loader may be: the game logs each of them
        constexpr size_t kMaxComplaintBytes = 300;

        /// Most entries (a string, a colour) whose lookups are checked in one input: a table can hold thousands in 64 KiB, and the lookups are not what is under test
        constexpr size_t kMaxCheckedEntries = 512;

        constexpr StringView kStringsRoot = "UIStrings";
        constexpr StringView kThemesRoot = "UIThemes";

        void CheckComplaints(const Vector<String>& complaints) {
            for (const String& complaint : complaints) {
                FUZZ_CHECK(!complaint.empty());
                FUZZ_CHECK(complaint.size() <= kMaxComplaintBytes);
                FUZZ_CHECK(!HasControlCharacter(StringView(complaint)));
            }
        }

        String Attribute(pugi::xml_node node, const char* name) {
            return node.attribute(name).as_string();
        }

        // =========================================================================
        // UIStrings
        // =========================================================================

        /// (language, key) -> text of the first `string` that says it with a key the table accepts, read from the document by pugixml alone
        using ExpectedStrings = Map<Pair<String, String>, String>;

        bool HasPluralForm(pugi::xml_node string) {
            for (const char* name : {"zero", "one", "two", "few", "many", "other"}) {
                if (string.attribute(name)) {
                    return true;
                }
            }
            return false;
        }

        ExpectedStrings ReadExpectedStrings(pugi::xml_node root) {
            ExpectedStrings expected;
            Set<Pair<String, String>> plurals;  // a first occurrence with forms takes the key and has no one text to expect
            for (const pugi::xml_node language : root.children("language")) {
                const String id = Attribute(language, "id");
                if (id.empty()) {
                    continue;
                }
                for (const pugi::xml_node string : language.children("string")) {
                    const String key = Attribute(string, "key");
                    if (key.empty() || key.find_first_of("}|") != String::npos) {
                        continue;
                    }
                    const auto name = MakePair(id, key);
                    if (HasPluralForm(string)) {
                        if (expected.find(name) == expected.end()) {
                            plurals.insert(name);
                        }
                    } else if (string.attribute("text") && plurals.count(name) == 0) {
                        expected.emplace(name, Attribute(string, "text"));
                    }
                }
            }
            return expected;
        }

        /// The texts the table gives for the first entries of @p expected, one string, to compare two tables
        String DigestStrings(UIStrings& table, const ExpectedStrings& expected) {
            String digest;
            size_t checked = 0;
            for (const auto& [id, text] : expected) {
                if (checked++ == kMaxCheckedEntries) {
                    break;
                }
                FUZZ_CHECK(table.SetLanguage(PoolString::Intern(id.first)));
                const auto found = table.Find(id.second);
                digest += found ? String(found->data(), found->size()) : String("<none>");
                digest += '\n';
            }
            for (const PoolString language : table.GetLanguages()) {
                digest += language.ToStringView().data();
                digest += ',';
            }
            return digest;
        }

        void CheckStrings(pugi::xml_node root) {
            const ExpectedStrings expected = ReadExpectedStrings(root);

            UIStrings table;
            CheckComplaints(table.LoadFromXml(XmlNode{root}));

            // Every string the file says with a good key is in the table, in its language, with the text of its first occurrence
            size_t checked = 0;
            for (const auto& [id, text] : expected) {
                if (checked++ == kMaxCheckedEntries) {
                    break;
                }
                const PoolString language = PoolString::Intern(id.first);
                FUZZ_CHECK(table.HasLanguage(language));
                FUZZ_CHECK(table.SetLanguage(language));
                const auto found = table.Find(id.second);
                FUZZ_CHECK(found.has_value());
                FUZZ_CHECK(StringView(found->data(), found->size()) == StringView(text));
                // A text with no reference resolves to itself, and a reference to this key gives this text
                if (!UIStrings::HasReferences(*found)) {
                    const String expectedText(found->data(), found->size());
                    FUZZ_CHECK(table.Resolve(*found) == expectedText);
                    const String reference = Format("{{#{}}}", id.second.c_str());
                    FUZZ_CHECK(table.Resolve(StringView(reference)) == expectedText);
                }
            }

            // The table has no empty key, no key with a closing brace or a bar, and no language twice
            FUZZ_CHECK(!table.Find("").has_value());
            FUZZ_CHECK(!table.Find("a}b").has_value());
            FUZZ_CHECK(!table.Find("a|b").has_value());
            const auto& languages = table.GetLanguages();
            for (size_t i = 0; i < languages.size() && i < kMaxCheckedEntries; ++i) {
                FUZZ_CHECK(!languages[i].Empty());
                FUZZ_CHECK(table.HasLanguage(languages[i]));
                for (size_t j = i + 1; j < languages.size() && j < kMaxCheckedEntries; ++j) {
                    FUZZ_CHECK(languages[i] != languages[j]);
                }
            }
            FUZZ_CHECK(languages.empty() || table.HasLanguage(table.GetDefaultLanguage()));

            // The same file again changes nothing; a fresh table gives the same texts
            const String before = DigestStrings(table, expected);
            CheckComplaints(table.LoadFromXml(XmlNode{root}));
            FUZZ_CHECK(DigestStrings(table, expected) == before);
            FUZZ_CHECK(table.GetLanguages().size() == languages.size());

            UIStrings fresh;
            fresh.LoadFromXml(XmlNode{root});
            FUZZ_CHECK(DigestStrings(fresh, expected) == before);
        }

        // =========================================================================
        // UIThemes
        // =========================================================================

        /// The colours of every (theme, token) the table has, in the order of its lists, to compare two tables
        String DigestThemes(UIThemes& table) {
            String digest;
            size_t checked = 0;
            for (const PoolString theme : table.GetThemes()) {
                for (const PoolString token : table.GetTokens()) {
                    if (checked++ == kMaxCheckedEntries) {
                        return digest;
                    }
                    if (!table.HasToken(theme, token.ToStringView())) {
                        digest += '-';
                        continue;
                    }
                    FUZZ_CHECK(table.SetTheme(theme));
                    const auto color = table.Find(token.ToStringView());
                    FUZZ_CHECK(color.has_value());
                    AppendFormat(digest, "{},{},{},{};", color->r, color->g, color->b, color->a);
                }
            }
            return digest;
        }

        void CheckThemes(pugi::xml_node root) {
            UIThemes table;
            CheckComplaints(table.LoadFromXml(XmlNode{root}));

            // The table has no empty or ill-named token, no token or theme twice, and every token is in some theme
            FUZZ_CHECK(!table.Find("").has_value());
            const auto& tokens = table.GetTokens();
            const auto& themes = table.GetThemes();
            for (size_t i = 0; i < tokens.size() && i < kMaxCheckedEntries; ++i) {
                FUZZ_CHECK(!tokens[i].Empty());
                FUZZ_CHECK(UIThemes::IsValidToken(tokens[i].ToStringView()));
                bool inSomeTheme = false;
                for (const PoolString theme : themes) {
                    inSomeTheme = inSomeTheme || table.HasToken(theme, tokens[i].ToStringView());
                }
                FUZZ_CHECK(inSomeTheme);
                for (size_t j = i + 1; j < tokens.size() && j < kMaxCheckedEntries; ++j) {
                    FUZZ_CHECK(tokens[i] != tokens[j]);
                }
            }
            for (size_t i = 0; i < themes.size() && i < kMaxCheckedEntries; ++i) {
                FUZZ_CHECK(!themes[i].Empty());
                FUZZ_CHECK(table.HasTheme(themes[i]));
                for (size_t j = i + 1; j < themes.size() && j < kMaxCheckedEntries; ++j) {
                    FUZZ_CHECK(themes[i] != themes[j]);
                }
            }
            FUZZ_CHECK(themes.empty() || table.HasTheme(table.GetDefaultTheme()));

            // A colour the table has is one the file says: in that theme, under a good name, with a value (the value may still be refused, so not the other way round)
            Set<Pair<String, String>> said;
            for (const pugi::xml_node theme : root.children("theme")) {
                for (const pugi::xml_node color : theme.children("color")) {
                    if (color.attribute("value")) {
                        said.emplace(Attribute(theme, "id"), Attribute(color, "name"));
                    }
                }
            }
            size_t checked = 0;
            for (const PoolString theme : themes) {
                for (const PoolString token : tokens) {
                    if (checked++ == kMaxCheckedEntries) {
                        break;
                    }
                    if (table.HasToken(theme, token.ToStringView())) {
                        FUZZ_CHECK(said.contains({String(theme.ToStringView().data(), theme.ToStringView().size()), String(token.ToStringView().data(), token.ToStringView().size())}));
                    }
                }
            }

            // The same file again changes nothing; a fresh table gives the same colours
            const String before = DigestThemes(table);
            CheckComplaints(table.LoadFromXml(XmlNode{root}));
            FUZZ_CHECK(DigestThemes(table) == before);
            FUZZ_CHECK(table.GetThemes().size() == themes.size());
            FUZZ_CHECK(table.GetTokens().size() == tokens.size());

            UIThemes fresh;
            fresh.LoadFromXml(XmlNode{root});
            FUZZ_CHECK(DigestThemes(fresh) == before);
        }

    }  // namespace

    /**
     * The input is an XML text. A root named `UIStrings` goes to the string table, `UIThemes` to the theme table, anything else to both (the loaders say what
     * they do with a file of the wrong kind). The tables are local instances: they are pure data and need no service.
     * The expected content is read from the document by pugixml alone, not by the loaders' code.
     */
    void FuzzUiTables(const uint8_t* data, size_t size) {
        // The text in a buffer of its own: pugixml reads a text that looks like UTF-16 or UTF-32 as words
        const String text(reinterpret_cast<const char*>(data), size);
        pugi::xml_document document;
        if (!document.load_buffer(text.data(), text.size())) {
            return;
        }
        const pugi::xml_node root = document.document_element();
        if (!root) {
            return;
        }
        const StringView rootName(root.name());
        if (rootName != kThemesRoot) {
            CheckStrings(root);
        }
        if (rootName != kStringsRoot) {
            CheckThemes(root);
        }
    }

}  // namespace BECore::Fuzz
