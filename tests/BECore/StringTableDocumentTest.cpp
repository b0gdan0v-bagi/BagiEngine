#include <BECore/Config/XmlDocument.h>
#include <BECore/Random/Rng.h>
#include <BECore/UI/UIStrings.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Widgets/StringTable/StringTableDocument.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kDemoShape = R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- The words of the tour. English is the default. -->
<UIStrings default="en">
    <language id="en">
        <string key="tour.next" text="Next"/>
        <!-- the steps -->
        <string key="tour.gem" text="This gem is a sprite."/>
        <string key="tour.rate" text="{rate} particles a second."/>
    </language>
    <language id="ru">
        <string key="tour.next" text="Дальше"/>
        <!-- the steps -->
        <string key="tour.gem" text="Этот самоцвет — спрайт."/>
        <string key="tour.rate" text="{rate} частиц в секунду."/>
    </language>
</UIStrings>
)";

        constexpr StringView kStressShape = R"(<?xml version="1.0"?>
<!-- The labels name a {#label.<k>} key. -->
<UIStrings default="en">
  <language id="en">
    <string key="label.0" text="Frame budget" />
    <string key="label.1" text="Draw calls" />
  </language>
  <language id="ru">
    <string key="label.0" text="Бюджет кадра" />
    <string key="label.1" text="Вызовы отрисовки" />
  </language>
</UIStrings>
)";

        constexpr StringView kPlural = R"(<UIStrings default="en">
  <language id="en">
    <string key="points" one="{n} point" other="{n} points"/>
  </language>
  <language id="ru">
    <string key="points" one="Очко" other="{n} очка"/>
  </language>
  <language id="ja">
    <string key="points" text="{n}点"/>
  </language>
</UIStrings>
)";

        constexpr size_t kEn = 0;
        constexpr size_t kRu = 1;
        constexpr size_t kJa = 2;

        UIPlural::Categories Forms(std::initializer_list<UIPluralCategory> categories) {
            UIPlural::Categories forms = 0;
            for (const UIPluralCategory category : categories) {
                forms |= UIPlural::Bit(category);
            }
            return forms;
        }

        void Load(StringTableDocument& table, StringView text) {
            String error;
            ASSERT_TRUE(table.Load(text, error)) << error.c_str();
        }

        String Build(const StringTableDocument& table) {
            String out;
            String error;
            EXPECT_TRUE(table.BuildText(out, error)) << error.c_str();
            return out;
        }

        size_t Row(const StringTableDocument& table, StringView key) {
            return Require(table.FindRow(key));
        }

        String Text(const StringTableDocument& table, StringView key, size_t language) {
            return String{table.GetText(Row(table, key), language).value_or("<missing>")};
        }

        String Form(const StringTableDocument& table, StringView key, size_t language, UIPluralCategory form) {
            return String{table.GetText(Row(table, key), language, form).value_or("<missing>")};
        }

        Vector<String> Keys(const StringTableDocument& table) {
            Vector<String> keys;
            for (size_t i = 0; i < table.GetRowCount(); ++i) {
                keys.emplace_back(table.GetKey(i));
            }
            return keys;
        }

        /// What the game would read from @p text
        void LoadStrings(UIStrings& strings, StringView text) {
            XmlDocument document;
            ASSERT_TRUE(document.LoadFromString(text));
            strings.LoadFromXml(document.GetRoot());
        }

        String Find(const UIStrings& strings, StringView key) {
            return String{strings.Find(key).value_or("<missing>")};
        }

        size_t Below(Rng& rng, size_t bound) {
            return rng.UniformInt<size_t>(0, bound - 1);
        }

        /// The last has no plural rules
        constexpr StringView kGeneratedIds[] = {"en", "ru", "xx"};

        /// A file as a person might lay it out: split lines, elements side by side, comments, empty languages, duplicates
        String GenerateFile(Rng& rng) {
            const StringView lineBreak = Below(rng, 2) == 0 ? "\n" : "\r\n";
            String text = Format("<UIStrings default=\"en\">{}", lineBreak);
            const size_t languages = 1 + Below(rng, 3);
            for (size_t language = 0; language < languages; ++language) {
                const size_t form = Below(rng, 8);
                if (form == 0) {
                    text.append(Format("  <language id=\"{}\"/>{}", kGeneratedIds[language], lineBreak));
                    continue;
                }
                text.append(Format("  <language id=\"{}\">", kGeneratedIds[language]));
                for (size_t i = 0, count = form == 1 ? 0 : Below(rng, 6); i < count; ++i) {
                    if (Below(rng, 4) != 0) {
                        text.append(Format("{}    ", lineBreak));
                    }
                    if (Below(rng, 4) == 0) {
                        text.append("<!-- note --> ");
                    }
                    const size_t key = Below(rng, 6);
                    const size_t kind = Below(rng, 8);
                    if (kind == 0) {
                        text.append(Format("<string key=\"k{}\"/>", key));
                    } else if (kind == 1) {
                        text.append(Format("<string key=\"k{}\" one=\"f{}\" other=\"o\"/>", key, i));
                    } else {
                        text.append(Format("<string key=\"k{}\" text=\"t{}\"></string>", key, i));
                    }
                    if (Below(rng, 4) == 0) {
                        text.append(" <!-- trailing -->");
                    }
                }
                text.append(Format("{}</language>{}", Below(rng, 4) == 0 ? StringView{} : lineBreak, lineBreak));
            }
            text.append("</UIStrings>");
            return text;
        }

        void ApplyRandomEdits(Rng& rng, StringTableDocument& table) {
            constexpr StringView kValues[] = {"", "x", "a & \"b\" <c>", "{n}", "one\ntwo"};
            String error;
            for (size_t i = 0, count = 1 + Below(rng, 12); i < count; ++i) {
                const size_t operation = Below(rng, 10);
                const String name = Format("k{}", Below(rng, 12));
                if (operation == 0 || table.GetRowCount() == 0) {
                    table.AddKey(name, error);
                    continue;
                }
                const size_t row = Below(rng, table.GetRowCount());
                if (operation == 1) {
                    table.DeleteKey(row);
                } else if (operation == 2) {
                    table.RenameKey(row, name, error);
                } else if (operation == 3) {
                    table.MakePlural(row, error);
                } else if (operation == 4) {
                    const auto form = static_cast<UIPluralCategory>(Below(rng, EnumUtils<UIPluralCategory>::Count()));
                    table.SetText(row, Below(rng, table.GetLanguages().size()), kValues[Below(rng, eastl::size(kValues))], form);
                } else {
                    table.SetText(row, Below(rng, table.GetLanguages().size()), kValues[Below(rng, eastl::size(kValues))]);
                }
            }
        }

        size_t CountOf(StringView text, StringView part) {
            size_t count = 0;
            for (size_t at = text.find(part); at != StringView::npos; at = text.find(part, at + 1)) {
                ++count;
            }
            return count;
        }

    }  // namespace

    TEST(StringTableDocumentTest, WithoutAnEditTheTextIsTheSameBytes) {
        String windows = "\xEF\xBB\xBF<UIStrings default='en'>\r\n\t<language id='en'><string  key='a'  text='A'></string></language>\r\n</UIStrings>";
        for (const StringView text : {kDemoShape, kStressShape, StringView{windows}}) {
            StringTableDocument table;
            Load(table, text);
            EXPECT_FALSE(table.IsDirty());
            EXPECT_EQ(Build(table), text);
        }
    }

    TEST(StringTableDocumentTest, AnEditThatIsTakenBackIsNoEdit) {
        StringTableDocument table;
        Load(table, kDemoShape);
        const size_t row = Row(table, "tour.next");
        String error;

        table.SetText(row, kEn, "Onwards");
        ASSERT_TRUE(table.RenameKey(row, "tour.onwards", error)) << error.c_str();
        EXPECT_TRUE(table.IsDirty());
        table.SetText(row, kEn, "Next");
        ASSERT_TRUE(table.RenameKey(row, "tour.next", error)) << error.c_str();
        EXPECT_FALSE(table.IsDirty());

        ASSERT_TRUE(table.AddKey("tour.new", error)) << error.c_str();
        EXPECT_TRUE(table.IsDirty());
        table.DeleteKey(Row(table, "tour.new"));
        EXPECT_FALSE(table.IsDirty());
        EXPECT_EQ(Build(table), kDemoShape);
    }

    TEST(StringTableDocumentTest, TheRowsAreTheDefaultLanguagesKeysThenTheOthers) {
        StringTableDocument table;
        Load(table, R"(<UIStrings default="en">
  <language id="ru"><string key="only.ru" text="x"/><string key="b" text="б"/></language>
  <language id="en"><string key="a" text="A"/><string key="b" text="B"/></language>
  <language id="de"/>
</UIStrings>)");

        ASSERT_EQ(table.GetLanguages().size(), 3u);
        EXPECT_EQ(table.GetLanguages()[0], "ru"_intern);
        EXPECT_EQ(table.GetDefaultLanguage(), 1u);
        EXPECT_EQ(Keys(table), (Vector<String>{"a", "b", "only.ru"}));
    }

    TEST(StringTableDocumentTest, MissingTranslationsAndDifferingPlaceholdersAreFound) {
        StringTableDocument table;
        Load(table, R"(<UIStrings default="en">
  <language id="en">
    <string key="same" text="{count} of {total}, {{not}}"/>
    <string key="differ" text="{count} coins"/>
    <string key="empty" text=""/>
    <string key="half" text="{x}"/>
  </language>
  <language id="ru">
    <string key="same" text="Всего {total}: {count}, {count} }"/>
    <string key="differ" text="{coins} монет"/>
    <string key="empty" text=""/>
    <string key="half"/>
  </language>
</UIStrings>)");

        EXPECT_FALSE(table.PlaceholdersDiffer(Row(table, "same")));
        EXPECT_TRUE(table.PlaceholdersDiffer(Row(table, "differ")));
        EXPECT_FALSE(table.IsMissing(Row(table, "empty")));
        EXPECT_TRUE(table.IsMissing(Row(table, "half"))) << "an element without a text is no translation";
        EXPECT_FALSE(table.PlaceholdersDiffer(Row(table, "half"))) << "a missing translation names nothing";

        table.SetText(Row(table, "differ"), kRu, "{count} монет");
        EXPECT_FALSE(table.PlaceholdersDiffer(Row(table, "differ")));
        table.SetText(Row(table, "half"), kRu, "");
        EXPECT_FALSE(table.IsMissing(Row(table, "half")));
        EXPECT_NE(Build(table).find("<string key=\"half\" text=\"\"/>"), String::npos) << "the element takes the text";
    }

    TEST(StringTableDocumentTest, SearchLooksAtTheKeyAndEveryText) {
        StringTableDocument table;
        Load(table, kDemoShape);
        const size_t row = Row(table, "tour.gem");

        EXPECT_TRUE(table.Matches(row, ""));
        EXPECT_TRUE(table.Matches(row, "UR.G"));
        EXPECT_TRUE(table.Matches(row, "самоцвет"));
        EXPECT_FALSE(table.Matches(row, "particles"));
    }

    TEST(StringTableDocumentTest, AddRenameDeleteAndAFilledTranslationKeepOrderAndComments) {
        StringTableDocument table;
        Load(table, kDemoShape);
        String error;

        ASSERT_TRUE(table.AddKey("tour.bye", error)) << error.c_str();
        table.SetText(Row(table, "tour.bye"), kEn, "Bye");
        table.SetText(Row(table, "tour.bye"), kRu, "Пока");
        ASSERT_TRUE(table.RenameKey(Row(table, "tour.gem"), "tour.sprite", error)) << error.c_str();
        table.DeleteKey(Row(table, "tour.next"));

        const Vector<StringTableDocument::Rename> renames = table.GetRenames();
        ASSERT_EQ(renames.size(), 1u);
        EXPECT_EQ(renames[0].from, "tour.gem");
        EXPECT_EQ(renames[0].to, "tour.sprite");
        EXPECT_EQ(table.GetFileKey(Row(table, "tour.sprite")), "tour.gem");
        EXPECT_EQ(Build(table), R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- The words of the tour. English is the default. -->
<UIStrings default="en">
    <language id="en">
        <!-- the steps -->
        <string key="tour.sprite" text="This gem is a sprite."/>
        <string key="tour.rate" text="{rate} particles a second."/>
        <string key="tour.bye" text="Bye"/>
    </language>
    <language id="ru">
        <!-- the steps -->
        <string key="tour.sprite" text="Этот самоцвет — спрайт."/>
        <string key="tour.rate" text="{rate} частиц в секунду."/>
        <string key="tour.bye" text="Пока"/>
    </language>
</UIStrings>
)");
    }

    TEST(StringTableDocumentTest, AFilledTranslationGoesAfterTheKeyAboveThatItsLanguageHas) {
        StringTableDocument table;
        Load(table, R"(<UIStrings default="en">
  <language id="en">
    <string key="a" text="A" />
    <string key="b" text="B" />
    <string key="c" text="C" />
    <string key="d" text="D" />
  </language>
  <language id="ru">
    <string key="b" text="б" />
  </language>
  <language id="de" />
</UIStrings>
)");
        for (const StringView key : {"a", "c", "d"}) {
            table.SetText(Row(table, key), kRu, "ru");
        }
        table.SetText(Row(table, "c"), 2, "C");

        EXPECT_EQ(Build(table), R"(<UIStrings default="en">
  <language id="en">
    <string key="a" text="A" />
    <string key="b" text="B" />
    <string key="c" text="C" />
    <string key="d" text="D" />
  </language>
  <language id="ru">
    <string key="a" text="ru" />
    <string key="b" text="б" />
    <string key="c" text="ru" />
    <string key="d" text="ru" />
  </language>
  <language id="de">
    <string key="c" text="C"/>
  </language>
</UIStrings>
)");
    }

    TEST(StringTableDocumentTest, QuotesAmpersandsAndLineBreaksReadBackFromACrlfFile) {
        constexpr StringView kText = "<UIStrings default=\"en\">\r\n  <language id=\"en\">\r\n    <string key=\"a\" text='old'/>\r\n    <!-- between -->\r\n    <string key=\"b\" text=\"B\"/>\r\n  "
                                     "</language>\r\n</UIStrings>\r\n";
        constexpr StringView kValue = "\"a\" & 'b' <c>\nsecond\tline";
        StringTableDocument table;
        Load(table, kText);
        String error;

        table.SetText(Row(table, "a"), kEn, kValue);
        table.SetText(Row(table, "b"), kEn, kValue);
        ASSERT_TRUE(table.AddKey("c", error)) << error.c_str();
        table.SetText(Row(table, "c"), kEn, kValue);
        const String built = Build(table);

        UIStrings strings;
        LoadStrings(strings, built);
        for (const StringView key : {"a", "b", "c"}) {
            EXPECT_EQ(Find(strings, key), kValue) << String{key}.c_str();
        }
        EXPECT_NE(built.find("\r\n    <!-- between -->\r\n    <string key=\"b\""), String::npos) << built.c_str();
        EXPECT_EQ(built.find('\n'), built.find("\r\n") + 1);
        for (size_t at = built.find('\n'); at != String::npos; at = built.find('\n', at + 1)) {
            EXPECT_EQ(built[at - 1], '\r') << "a bare line break at byte " << at;
        }
    }

    TEST(StringTableDocumentTest, ADuplicateShowsTheFirstAndRenameAndDeleteTakeEveryCopy) {
        constexpr StringView kText = R"(<UIStrings default="en">
  <language id="en">
    <string key="a" text="first"/>
    <string key="a" text="second"/>
    <string key="b" text="B"/>
  </language>
  <language id="en">
    <string key="a" text="third"/>
  </language>
</UIStrings>
)";
        StringTableDocument table;
        Load(table, kText);
        ASSERT_EQ(table.GetLanguages().size(), 1u);
        EXPECT_EQ(Text(table, "a", kEn), "first");

        String error;
        ASSERT_TRUE(table.RenameKey(Row(table, "a"), "z", error)) << error.c_str();
        UIStrings renamed;
        const String built = Build(table);
        LoadStrings(renamed, built);
        EXPECT_EQ(Find(renamed, "a"), "<missing>");
        EXPECT_EQ(Find(renamed, "z"), "first");

        table.DeleteKey(Row(table, "z"));
        EXPECT_EQ(Build(table), R"(<UIStrings default="en">
  <language id="en">
    <string key="b" text="B"/>
  </language>
  <language id="en">
  </language>
</UIStrings>
)");
    }

    TEST(StringTableDocumentTest, ADeletedNameCanBeTakenAndTwoKeysCanSwap) {
        StringTableDocument table;
        Load(table, kStressShape);
        String error;

        ASSERT_TRUE(table.RenameKey(Row(table, "label.0"), "label.x", error)) << error.c_str();
        ASSERT_TRUE(table.RenameKey(Row(table, "label.1"), "label.0", error)) << error.c_str();
        ASSERT_TRUE(table.RenameKey(Row(table, "label.x"), "label.1", error)) << error.c_str();
        UIStrings swapped;
        LoadStrings(swapped, Build(table));
        EXPECT_EQ(Find(swapped, "label.0"), "Draw calls");
        EXPECT_EQ(Find(swapped, "label.1"), "Frame budget");

        table.DeleteKey(Row(table, "label.0"));
        ASSERT_TRUE(table.AddKey("label.0", error)) << error.c_str();
        UIStrings readded;
        LoadStrings(readded, Build(table));
        EXPECT_EQ(Find(readded, "label.0"), "");
    }

    TEST(StringTableDocumentTest, ANewKeyIsPlainAndFree) {
        StringTableDocument table;
        Load(table, R"(<UIStrings default="en"><language id="en"><string key="old key" text="x"/><string key="a" text="y"/></language></UIStrings>)");
        String error;

        for (const StringView key : {"", "with space", "brace}", "quote\"", "a"}) {
            EXPECT_FALSE(table.AddKey(key, error)) << String{key}.c_str();
        }
        EXPECT_FALSE(table.RenameKey(Row(table, "old key"), "a", error));
        EXPECT_FALSE(table.IsDirty());
        ASSERT_TRUE(table.RenameKey(Row(table, "old key"), "new.key-1_B", error)) << error.c_str();
        ASSERT_TRUE(table.RenameKey(Row(table, "new.key-1_B"), "old key", error)) << "the file's key comes back: " << error.c_str();
        EXPECT_FALSE(table.IsDirty());
    }

    TEST(StringTableDocumentTest, AControlCharacterIsRefusedAtTheBuild) {
        StringTableDocument table;
        Load(table, kStressShape);
        table.SetText(Row(table, "label.0"), kEn, "bell\a");

        String out = "untouched";
        String error;
        EXPECT_FALSE(table.BuildText(out, error));
        EXPECT_FALSE(error.empty());
        EXPECT_EQ(out, "untouched");
    }

    TEST(StringTableDocumentTest, ATextThatIsNoStringTableIsAnError) {
        StringTableDocument table;
        Load(table, kStressShape);
        for (const StringView text : {"", "<UIStrings><language id=\"en\">", "<UIThemes/>"}) {
            String error;
            EXPECT_FALSE(table.Load(text, error)) << String{text}.c_str();
            EXPECT_FALSE(error.empty());
            EXPECT_EQ(table.GetRowCount(), 0u);
            EXPECT_TRUE(table.GetLanguages().empty());
            EXPECT_FALSE(table.IsDirty());
        }
        String error;
        ASSERT_TRUE(table.Load("<UIStrings/>", error)) << error.c_str();
        EXPECT_FALSE(table.AddKey("a", error));
    }

    TEST(StringTableDocumentTest, APluralKeyIsReadByFormAndAFormIsWrittenIntoItsString) {
        StringTableDocument table;
        Load(table, kPlural);
        const size_t row = Row(table, "points");

        EXPECT_TRUE(table.IsPlural(row));
        EXPECT_FALSE(table.GetText(row, kEn)) << "a cell with forms has no plain text";
        EXPECT_EQ(Form(table, "points", kEn, UIPluralCategory::One), "{n} point");
        EXPECT_EQ(Form(table, "points", kJa, UIPluralCategory::Other), "{n}点");
        using enum UIPluralCategory;
        EXPECT_EQ(table.GetRowForms(row), Forms({One, Few, Many, Other}));
        EXPECT_EQ(table.GetCellForms(row, kEn), Forms({One, Other}));
        EXPECT_EQ(table.GetCellForms(row, kJa), Forms({Other}));
        EXPECT_TRUE(table.IsMissing(row)) << "ru lacks few and many";
        EXPECT_FALSE(table.PlaceholdersDiffer(row)) << "one form without {n} is fine";
        EXPECT_TRUE(table.Matches(row, "Очко"));
        EXPECT_FALSE(table.IsDirty());
        EXPECT_EQ(Build(table), kPlural);

        table.SetText(row, kRu, "{n} очка", Few);
        table.SetText(row, kRu, "{n} очков", Many);

        EXPECT_FALSE(table.IsMissing(row));
        EXPECT_NE(Build(table).find("<string key=\"points\" one=\"Очко\" other=\"{n} очка\" few=\"{n} очка\" many=\"{n} очков\"/>"), String::npos) << Build(table).c_str();
    }

    TEST(StringTableDocumentTest, AFormBesideAPlainTextMovesItIntoOtherAndALanguageWithoutTheKeyGetsAString) {
        StringTableDocument table;
        Load(table, R"(<UIStrings default="en">
  <language id="en">
    <string key="points" one="{n} point" other="{n} points"/>
  </language>
  <language id="ru">
    <string key="points" text="Очки: {n}"/>
  </language>
  <language id="de"/>
</UIStrings>)");
        const size_t row = Row(table, "points");

        table.SetText(row, kRu, "Очки: {n}!", UIPluralCategory::Other);
        EXPECT_EQ(table.GetForms(row, kRu), 0u) << "other alone stays a plain text";

        table.SetText(row, kRu, "{n} очко", UIPluralCategory::One);
        table.SetText(row, 2, "{n} Punkt", UIPluralCategory::One);

        EXPECT_EQ(Form(table, "points", kRu, UIPluralCategory::Other), "Очки: {n}!");
        const String text = Build(table);
        UIStrings strings;
        ASSERT_NO_FATAL_FAILURE(LoadStrings(strings, text));
        strings.SetDefaultLanguage("ru"_intern);
        EXPECT_EQ(Find(strings, "points"), "Очки: {n}!");
        EXPECT_NE(text.find("<string key=\"points\" one=\"{n} очко\" other=\"Очки: {n}!\"/>"), String::npos) << text.c_str();
        EXPECT_NE(text.find("<string key=\"points\" one=\"{n} Punkt\"/>"), String::npos) << text.c_str();
    }

    TEST(StringTableDocumentTest, AKeyMadePluralKeepsItsTextsAsOtherThroughARenameAndADeletion) {
        StringTableDocument table;
        Load(table, R"(<UIStrings default="en">
  <language id="en">
    <string key="points" text="Points" />
    <string key="other" text="Other" />
  </language>
  <language id="xx">
    <string key="points" text="Xx" />
  </language>
</UIStrings>)");
        String error;

        ASSERT_TRUE(table.MakePlural(Row(table, "points"), error)) << error.c_str();
        EXPECT_FALSE(table.MakePlural(Row(table, "points"), error));
        ASSERT_TRUE(table.RenameKey(Row(table, "points"), "score", error)) << error.c_str();

        String text = Build(table);
        EXPECT_NE(text.find("<string key=\"score\" other=\"Points\" />"), String::npos) << text.c_str();
        EXPECT_NE(text.find("<string key=\"score\" text=\"Xx\" />"), String::npos) << "no plural rules, so no form: " << text.c_str();

        table.DeleteKey(Row(table, "score"));
        text = Build(table);
        EXPECT_EQ(text.find("score"), String::npos) << text.c_str();
        EXPECT_NE(text.find("<string key=\"other\" text=\"Other\" />"), String::npos) << text.c_str();
    }

    TEST(StringTableDocumentTest, AnAddedKeyIsMadePluralAndALanguageWithNoRulesMakesNone) {
        StringTableDocument table;
        Load(table, kStressShape);
        String error;
        ASSERT_TRUE(table.AddKey("points", error)) << error.c_str();

        ASSERT_TRUE(table.MakePlural(Row(table, "points"), error)) << error.c_str();
        EXPECT_NE(Build(table).find("<string key=\"points\" other=\"\" />"), String::npos) << Build(table).c_str();

        Load(table, R"(<UIStrings><language id="xx"><string key="a" text="A"/></language></UIStrings>)");
        EXPECT_FALSE(table.MakePlural(Row(table, "a"), error));
        EXPECT_FALSE(error.empty());
        EXPECT_FALSE(table.IsDirty());
    }

    TEST(StringTableDocumentTest, AGeneratedFileReadsBackAsTheEditedTableAndKeepsItsComments) {
        constexpr uint64_t kCases = 2000;
        for (uint64_t seed = 0; seed < kCases; ++seed) {
            Rng rng(seed);
            const String text = GenerateFile(rng);
            StringTableDocument table;
            ASSERT_NO_FATAL_FAILURE(Load(table, text));
            ApplyRandomEdits(rng, table);

            const String built = Build(table);
            SCOPED_TRACE(Format("seed {}\n{}\n---\n{}", seed, text, built).c_str());
            StringTableDocument read;
            ASSERT_NO_FATAL_FAILURE(Load(read, built));
            ASSERT_EQ(read.GetRowCount(), table.GetRowCount());
            ASSERT_EQ(read.GetLanguages().size(), table.GetLanguages().size());
            for (size_t row = 0; row < table.GetRowCount(); ++row) {
                const auto found = read.FindRow(table.GetKey(row));
                ASSERT_TRUE(found) << String{table.GetKey(row)}.c_str();
                for (size_t language = 0; language < table.GetLanguages().size(); ++language) {
                    ASSERT_EQ(read.GetText(*found, language), table.GetText(row, language)) << String{table.GetKey(row)}.c_str() << " in language " << language;
                    ASSERT_EQ(read.GetForms(*found, language), table.GetForms(row, language)) << String{table.GetKey(row)}.c_str() << " in language " << language;
                    for (const UIPluralCategory form : EnumUtils<UIPluralCategory>::Values()) {
                        ASSERT_EQ(read.GetText(*found, language, form), table.GetText(row, language, form)) << String{table.GetKey(row)}.c_str() << " in language " << language;
                    }
                }
            }
            ASSERT_EQ(CountOf(built, "<!--"), CountOf(text, "<!--"));
            ASSERT_EQ(CountOf(built, "\r"), text.find('\r') == String::npos ? 0u : CountOf(built, "\n"));
        }
    }

}  // namespace BECore::Tests
