#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Format/Format.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using Migrate::XmlTextDocument;
    using Migrate::XmlTextElement;
    using Migrate::XmlTextNodeKind;

    namespace {

        constexpr StringView kNested = "<?xml version=\"1.0\"?>\n<r>\n  <p>\n    <a/>\n    <b/>\n  </p>\n</r>\n";

        UniquePtr<XmlTextDocument> Parsed(StringView text) {
            auto parsed = XmlTextDocument::Parse(text);
            if (!parsed) {
                ADD_FAILURE() << parsed.error().ToString().c_str() << " in " << String(text).c_str();
                return nullptr;
            }
            return std::move(*parsed);
        }

        /// The text of @p text after @p edit
        String Edited(StringView text, FunctionRef<void(XmlTextDocument&)> edit) {
            auto document = Parsed(text);
            if (!document) {
                return {};
            }
            edit(*document);
            return document->ToText();
        }

        /// The child, or a failure of the case and @p element itself, so that the case goes on without a null
        XmlTextElement& ChildOf(XmlTextElement& element, StringView name) {
            if (XmlTextElement* child = element.Child(name); child != nullptr) {
                return *child;
            }
            ADD_FAILURE() << "no child <" << String(name).c_str() << "> in <" << element.Name().c_str() << ">";
            return element;
        }

        /// The `p` child of the root
        XmlTextElement& P(XmlTextDocument& document) {
            return ChildOf(document.Root(), "p");
        }

        void Add(XmlTextElement& element, StringView fragment, Optional<size_t> position = std::nullopt, bool expand = true) {
            const auto added = element.AddChild(fragment, position, expand);
            EXPECT_TRUE(added.has_value()) << (added ? "" : added.error().ToString().c_str());
        }

        String Joined(const Vector<XmlTextElement*>& elements) {
            String names;
            for (const XmlTextElement* element : elements) {
                names += element->Name();
                names.push_back(' ');
            }
            return names;
        }

        String Nested(size_t depth) {
            String text;
            for (size_t i = 0; i < depth; ++i) {
                text += "<a>";
            }
            for (size_t i = 0; i < depth; ++i) {
                text += "</a>";
            }
            return text;
        }

        // ---- round trips ------------------------------------------------------------------------------------------------------

        struct RoundTripCase {
            const char* name;
            StringView text;
        };

        const RoundTripCase kRoundTrips[] = {
            {"greater_than_in_a_value", "<a b=\"x > y\" c='1 > 0'><d e=\"&gt;\" /></a>"},
            {"comment_with_dashes_and_brackets", "<a><!-- a - b -> c > d <e/> --><b/></a>"},
            {"cdata", "<a><![CDATA[ <not> & an <element> ]]><b/></a>"},
            {"prolog_and_epilog", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!-- head -->\n<?pi data?>\n<a/>\n<!-- tail -->\n"},
            {"doctype_with_a_subset", "<?xml version=\"1.0\"?>\n<!DOCTYPE a [ <!ENTITY e \"x>y\"> ]>\n<a>&e;</a>\n"},
            {"single_quotes_and_spaces_around_equals", "<a b = 'x'  c =\"y\"\td\n=\n'z'/>"},
            {"entities_kept_as_written", "<a t=\"&quot;q&quot; &amp; &#65; &#x42; &apos;\"/>"},
            {"crlf", "<?xml version=\"1.0\"?>\r\n<a>\r\n  <b c=\"1\"\r\n     d=\"2\" />\r\n</a>\r\n"},
            {"no_final_newline", "<a><b/></a>"},
            {"bom", "\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<a/>\n"},
            {"tabs", "<a>\n\t<b>\n\t\t<c\t d=\"1\"\t/>\n\t</b>\n</a>\n"},
            {"text_content_and_mixed", "<a>hello <b>w</b> world &amp; more</a>"},
            {"end_tag_padding", "<a><b>x</b ></a >\n"},
            {"attributes_on_separate_lines", "<a\n  b=\"1\"\n  c=\"2\"\n>\n</a>\n"},
            {"unicode", "<a t=\"Привет, 麻雀 🀄\"><!-- 東 --></a>"},
            {"namespaces_and_dots", "<ns:a x.y=\"1\" xml:lang=\"en\"><ns:b/></ns:a>"},
            {"self_closing_with_space", "<a><b c=\"1\" /><d/></a>"},
            {"name_beyond_ascii", "<дом цвет=\"1\"><окно/></дом>"},
        };

    }  // namespace

    class XmlTextRoundTripTest : public ::testing::TestWithParam<RoundTripCase> {};

    TEST_P(XmlTextRoundTripTest, WritesTheBytesItRead) {
        auto document = Parsed(GetParam().text);
        ASSERT_TRUE(document);
        EXPECT_EQ(document->ToText(), String(GetParam().text));
    }

    INSTANTIATE_TEST_SUITE_P(XmlTextDocument, XmlTextRoundTripTest, ::testing::ValuesIn(kRoundTrips),
                             [](const ::testing::TestParamInfo<RoundTripCase>& info) { return info.param.name; });  //-NoStd: gtest's name generator

    TEST(XmlTextDocumentTest, AFileOnDiskComesBackWithItsBytes) {
        const StringView bytes = "\xEF\xBB\xBF<a>\r\n<b x='1'/>\r\n</a>";
        const TestTempFolder folder("xml_text");
        const Path path = folder.PathOf("f.xml");
        WriteFile(path, bytes);
        auto document = Parsed(ReadFile(path));
        ASSERT_TRUE(document);
        EXPECT_EQ(document->ToText(), String(bytes));
    }

    TEST(XmlTextDocumentTest, TheConfigFilesOfTheEngineRoundTripAndAnEditAndItsUndoLeaveTheirBytes) {
        const Path root(BagiContentRoots::kEngine);
        Vector<String> folders;
        const auto listed = WalkDirectory(root, WalkMode::Folder, [&](StringView name, FileKind kind) {
            if (kind == FileKind::Directory && !name.starts_with("build") && name != ".git" && name != ".venv" && name != "external" && name != "node_modules") {
                folders.push_back(String(name));
            }
            return true;
        });
        ASSERT_TRUE(listed.has_value()) << listed.error().c_str();

        bool sceneSeen = false;
        for (const String& folder : folders) {
            const Path top = root / folder;
            const auto walked = WalkDirectory(top, WalkMode::Tree, [&](StringView relative, FileKind kind) {
                const String inRoot = folder + "/" + String(relative);
                const StringView path = inRoot;
                const bool underConfig = path.starts_with("config/") || path.find("/config/") != StringView::npos;
                if (kind != FileKind::File || !path.ends_with(".xml") || !underConfig || path.find("node_modules/") != StringView::npos) {
                    return true;
                }
                sceneSeen = sceneSeen || path.ends_with("SceneConfig.xml");
                const String bytes = ReadFile(root / inRoot);
                auto document = Parsed(bytes);
                if (!document) {
                    ADD_FAILURE() << inRoot.c_str();
                    return true;
                }
                EXPECT_TRUE(document->ToText() == bytes) << inRoot.c_str();
                document->Root().Set("zzz", "1");
                EXPECT_TRUE(document->ToText() != bytes) << inRoot.c_str();
                document->Root().Remove("zzz");
                EXPECT_TRUE(document->ToText() == bytes) << inRoot.c_str();
                return true;
            });
            EXPECT_TRUE(walked.has_value()) << folder.c_str();
        }
        EXPECT_TRUE(sceneSeen);
    }

    // ---- the tree -------------------------------------------------------------------------------------------------------------

    TEST(XmlTextDocumentTest, TheTreeHasNamesAttributesChildrenLinesAndColumns) {
        auto document = Parsed("<?xml version=\"1.0\"?>\n<root>\n  <!-- c -->\n  <a x=\"1\" y='&quot;2&quot;'>text<b/></a>\n</root>\n");
        ASSERT_TRUE(document);
        XmlTextElement& root = document->Root();
        EXPECT_EQ(root.Name(), "root");
        EXPECT_EQ(root.Line(), 2u);
        EXPECT_EQ(root.Column(), 1u);
        XmlTextElement& a = ChildOf(root, "a");
        EXPECT_EQ(a.Line(), 4u);
        EXPECT_EQ(a.Column(), 3u);
        const Vector<Pair<String, String>> items = a.Items();
        ASSERT_EQ(items.size(), 2u);
        EXPECT_EQ(items[0].first, "x");
        EXPECT_EQ(items[0].second, "1");
        EXPECT_EQ(items[1].first, "y");
        EXPECT_EQ(items[1].second, "\"2\"");
        EXPECT_EQ(Require(a.GetRaw("y")), "&quot;2&quot;");
        EXPECT_FALSE(a.Get("missing").has_value());
        Vector<XmlTextNodeKind> kinds;
        for (const auto& node : root.Children()) {
            if (node.element == nullptr) {
                kinds.push_back(node.kind);
            }
        }
        EXPECT_TRUE((kinds == Vector<XmlTextNodeKind>{XmlTextNodeKind::Text, XmlTextNodeKind::Comment, XmlTextNodeKind::Text, XmlTextNodeKind::Text}));
        EXPECT_EQ(ChildOf(a, "b").Parent(), &a);
        EXPECT_EQ(Joined(root.Descendants()), "root a b ");
        EXPECT_EQ(Joined(root.FindAll([](const XmlTextElement& e) { return e.Has("x"); })), "a ");
    }

    TEST(XmlTextDocumentTest, ColumnsCountCodePoints) {
        auto document = Parsed("<r t=\"麻雀\"><a/></r>");
        ASSERT_TRUE(document);
        EXPECT_EQ(ChildOf(document->Root(), "a").Column(), 11u);
    }

    TEST(XmlTextDocumentTest, DecodingFollowsAParser) {
        auto entities = Parsed("<a v=\"x&#10;y&#x41;&lt;&amp;&gt;&quot;&apos;&unknown;\"/>");
        ASSERT_TRUE(entities);
        EXPECT_EQ(Require(entities->Root().Get("v")), "x\nyA<&>\"'&unknown;");
        auto breaks = Parsed("<a v=\"line\nbreak\ttab\r\nend\"/>");
        ASSERT_TRUE(breaks);
        EXPECT_EQ(Require(breaks->Root().Get("v")), "line break tab end");
        // A reference that names no character stays, so nothing is made up for it
        auto nonsense = Parsed("<a v=\"&#xD800;&#1114112;&#99999999999999999999;&#;&#x;&#12\"/>");
        ASSERT_TRUE(nonsense);
        EXPECT_EQ(Require(nonsense->Root().Get("v")), "&#xD800;&#1114112;&#99999999999999999999;&#;&#x;&#12");
    }

    TEST(XmlTextDocumentTest, IndentOfElements) {
        auto document = Parsed("<?xml version=\"1.0\"?>\n<r>\n    <a>\n        <b/><c/>\n    </a>\n</r>\n");
        ASSERT_TRUE(document);
        XmlTextElement& a = ChildOf(document->Root(), "a");
        EXPECT_EQ(Require(document->Root().Indent()), "");
        EXPECT_EQ(Require(a.Indent()), "    ");
        EXPECT_EQ(Require(ChildOf(a, "b").Indent()), "        ");
        EXPECT_FALSE(ChildOf(a, "c").Indent().has_value());
        EXPECT_EQ(document->IndentUnit(), "    ");

        auto inline_ = Parsed("<r><a/></r>");
        ASSERT_TRUE(inline_);
        EXPECT_FALSE(ChildOf(inline_->Root(), "a").Indent().has_value());
        EXPECT_EQ(inline_->IndentUnit(), "  ");
        auto afterProlog = Parsed("<?xml version=\"1.0\"?><r/>");
        ASSERT_TRUE(afterProlog);
        EXPECT_FALSE(afterProlog->Root().Indent().has_value());
    }

    // ---- errors ---------------------------------------------------------------------------------------------------------------

    TEST(XmlTextDocumentTest, MalformedXmlIsOneErrorWithLineAndColumn) {
        struct Case {
            StringView text;
            StringView message;
            uint32_t line;
            uint32_t column;
        };
        const Case cases[] = {
            {"", "no root element", 1, 1},
            {"<a>", "the element <a> is not closed", 1, 1},
            {"<a></b>", "does not close <a>", 1, 4},
            {"<a>\n  <b>\n</a>", "does not close <b>", 3, 1},
            {"<a b=\"1\" b=\"2\"/>", "repeated", 1, 10},
            {"<a b=\"1\"c=\"2\"/>", "whitespace expected", 1, 9},
            {"<a b=1/>", "quoted value", 1, 6},
            {"<a b=\"x<y\"/>", "'<' in the value", 1, 8},
            {"<a b=\"x/>", "is not closed", 1, 6},
            {"<a><!-- never closed </a>", "comment is not closed", 1, 4},
            {"<a><![CDATA[ x </a>", "CDATA section is not closed", 1, 4},
            {"<a/>\n<b/>", "content after the root element", 2, 1},
            {"text <a/>", "before the root element", 1, 1},
            {"<a><!DOCTYPE x></a>", "declaration inside an element", 1, 4},
            {"<a b>", "'=' expected", 1, 5},
            {"<a / >", "'>' expected after '/'", 1, 5},
            {"<a></a x>", "'>' expected in the end tag", 1, 8},
            {"<!DOCTYPE a [<!ENTITY e 'x'>\n<a/>", "the DOCTYPE is not closed", 1, 1},
            {"<>", "an element name expected", 1, 2},
            {"<a 1=\"2\"/>", "an attribute name expected", 1, 4},
        };
        for (const Case& c : cases) {
            SCOPED_TRACE(String(c.text).c_str());
            const auto parsed = XmlTextDocument::Parse(c.text);
            ASSERT_FALSE(parsed.has_value());
            EXPECT_TRUE(parsed.error().message.find(String(c.message)) != String::npos) << parsed.error().message.c_str();
            EXPECT_EQ(parsed.error().line, c.line);
            EXPECT_EQ(parsed.error().column, c.column);
            EXPECT_EQ(parsed.error().ToString(), Format("{}:{}: {}", c.line, c.column, parsed.error().message));
        }
    }

    TEST(XmlTextDocumentTest, ATextThatIsNotUtf8IsRefusedWithTheLine) {
        // A byte that starts nothing, an overlong form, a surrogate, a value past the last code point and a sequence cut off
        const StringView bad[] = {"<a>\n\xff</a>", "<a>\n\xc0\xaf</a>", "<a>\n\xed\xa0\x80</a>", "<a>\n\xf4\x90\x80\x80</a>", "<a>\n\xe6\x9d</a>"};
        for (const StringView text : bad) {
            const auto parsed = XmlTextDocument::Parse(text);
            ASSERT_FALSE(parsed.has_value());
            EXPECT_EQ(parsed.error().message, "the file is not UTF-8");
            EXPECT_EQ(parsed.error().line, 2u);
            EXPECT_EQ(parsed.error().column, 1u);
        }
        EXPECT_TRUE(XmlTextDocument::Parse("<a>\xEF\xBF\xBD</a>").has_value());
    }

    TEST(XmlTextDocumentTest, NestingPastTheLimitIsRefusedAtTheElement) {
        EXPECT_TRUE(XmlTextDocument::Parse(Nested(ReaderLimits::kMaxXmlNesting)).has_value());
        const auto deeper = XmlTextDocument::Parse(Nested(ReaderLimits::kMaxXmlNesting + 1));
        ASSERT_FALSE(deeper.has_value());
        EXPECT_TRUE(deeper.error().message.find("nested deeper") != String::npos) << deeper.error().message.c_str();
        EXPECT_EQ(deeper.error().line, 1u);
        EXPECT_EQ(deeper.error().column, ReaderLimits::kMaxXmlNesting * 3 + 1);
    }

    TEST(XmlTextDocumentTest, ATextPastTheSizeLimitIsRefused) {
        String text = "<a>";
        text.append(ReaderLimits::kMaxXmlDocumentBytes - 7, ' ');
        text += "</a>";
        EXPECT_TRUE(XmlTextDocument::Parse(text).has_value());
        text.push_back(' ');
        const auto longer = XmlTextDocument::Parse(text);
        ASSERT_FALSE(longer.has_value());
        EXPECT_EQ(longer.error().line, 1u);
        EXPECT_EQ(longer.error().column, 1u);
    }

    // ---- attributes -----------------------------------------------------------------------------------------------------------

    TEST(XmlTextDocumentTest, SetKeepsThePlaceTheQuotesAndTheRestOfTheTag) {
        const StringView text = "<a  x = 'old'\ty=\"2\"  z='3' />";
        EXPECT_EQ(Edited(text, [](XmlTextDocument& d) { d.Root().Set("x", "new"); }), "<a  x = 'new'\ty=\"2\"  z='3' />");
        EXPECT_EQ(Edited(text, [](XmlTextDocument& d) { d.Root().Set("y", "5"); }), "<a  x = 'old'\ty=\"5\"  z='3' />");
    }

    TEST(XmlTextDocumentTest, SetToTheSameValueLeavesTheRawText) {
        const StringView text = "<a t=\"&quot;q&quot; &amp; &#65;\"/>";
        EXPECT_EQ(Edited(text, [](XmlTextDocument& d) { d.Root().Set("t", "\"q\" & A"); }), String(text));
    }

    TEST(XmlTextDocumentTest, AForbiddenControlCharacterIsWrittenAsAReferenceAgain) {
        const String text = Edited("<a from=\"x&#1;y\"/>", [](XmlTextDocument& d) { d.Root().Set("to", Require(d.Root().Get("from"))); });
        EXPECT_EQ(text, "<a from=\"x&#1;y\" to=\"x&#1;y\"/>");
    }

    TEST(XmlTextDocumentTest, SetEscapesWhatItWrites) {
        EXPECT_EQ(Edited("<a t='x'/>", [](XmlTextDocument& d) { d.Root().Set("t", "it's <&> \"q\""); }), "<a t='it&apos;s &lt;&amp;> \"q\"'/>");
        EXPECT_EQ(Edited("<a t=\"x\"/>", [](XmlTextDocument& d) { d.Root().Set("t", "it's <&> \"q\"\n\t"); }), "<a t=\"it's &lt;&amp;> &quot;q&quot;&#10;&#9;\"/>");
        EXPECT_EQ(Edited("<a/>", [](XmlTextDocument& d) { d.Root().Set("t", "a&b"); }), "<a t=\"a&amp;b\"/>");
    }

    TEST(XmlTextDocumentTest, ANewAttributeGoesLastOnTheSameLine) {
        const auto set = [](XmlTextDocument& d) { d.Root().Set("z", "3"); };
        EXPECT_EQ(Edited("<a x=\"1\" y=\"2\">t</a>", set), "<a x=\"1\" y=\"2\" z=\"3\">t</a>");
        EXPECT_EQ(Edited("<a x=\"1\" />", set), "<a x=\"1\" z=\"3\" />");
        EXPECT_EQ(Edited("<a>t</a>", set), "<a z=\"3\">t</a>");
        EXPECT_EQ(Edited("<a/>", set), "<a z=\"3\"/>");
    }

    TEST(XmlTextDocumentTest, ANewAttributeOfAMultiLineTagGoesOnALineOfItsOwn) {
        const StringView scene = "<r>\n  <scene\n      type=\"Scene\"\n      name=\"Main\">\n    <n/>\n  </scene>\n</r>\n";
        EXPECT_EQ(Edited(scene, [](XmlTextDocument& d) { ChildOf(d.Root(), "scene").Set("contentVersion", "2"); }),
                  "<r>\n  <scene\n      type=\"Scene\"\n      name=\"Main\"\n      contentVersion=\"2\">\n    <n/>\n  </scene>\n</r>\n");
        // The style of the file: CRLF stays, a tab indentation stays, a tag closed on its own line keeps that
        EXPECT_EQ(Edited("<a\r\n\tx=\"1\"\r\n/>\r\n", [](XmlTextDocument& d) { d.Root().Set("y", "2"); }), "<a\r\n\tx=\"1\"\r\n\ty=\"2\"\r\n/>\r\n");
        EXPECT_EQ(Edited("<node name=\"Menu\"\n      layer=\"10\">\n</node>\n", [](XmlTextDocument& d) { d.Root().Set("k", "v"); }),
                  "<node name=\"Menu\"\n      layer=\"10\"\n      k=\"v\">\n</node>\n");
    }

    TEST(XmlTextDocumentTest, RemovingAnAttributeTakesItsWhitespaceWithIt) {
        const auto remove = [](StringView text, StringView name) { return Edited(text, [&](XmlTextDocument& d) { d.Root().Remove(name); }); };
        const StringView text = "<a x=\"1\" y=\"2\" z=\"3\"/>";
        EXPECT_EQ(remove(text, "y"), "<a x=\"1\" z=\"3\"/>");
        EXPECT_EQ(remove(text, "x"), "<a y=\"2\" z=\"3\"/>");
        EXPECT_EQ(remove(text, "z"), "<a x=\"1\" y=\"2\"/>");
        EXPECT_EQ(remove("<a x=\"1\" />", "x"), "<a />");
        const StringView multi = "<a\n  x=\"1\"\n  y=\"2\"\n  z=\"3\">\n</a>";
        EXPECT_EQ(remove(multi, "y"), "<a\n  x=\"1\"\n  z=\"3\">\n</a>");
        EXPECT_EQ(remove(multi, "x"), "<a\n  y=\"2\"\n  z=\"3\">\n</a>");
        EXPECT_EQ(remove(text, "nope"), String(text));
    }

    TEST(XmlTextDocumentTest, RemoveReportsWhetherThereWasAnAttribute) {
        auto document = Parsed("<a x=\"1\"/>");
        ASSERT_TRUE(document);
        EXPECT_TRUE(document->Root().Remove("x"));
        EXPECT_FALSE(document->Root().Remove("x"));
    }

    TEST(XmlTextDocumentTest, SetAfterRemovePutsTheAttributeLast) {
        EXPECT_EQ(Edited("<a x=\"1\" y=\"2\"/>",
                         [](XmlTextDocument& d) {
                             d.Root().Remove("x");
                             d.Root().Set("x", "9");
                         }),
                  "<a y=\"2\" x=\"9\"/>");
    }

    TEST(XmlTextDocumentTest, SetOfTheTypeChangesItInPlace) {
        EXPECT_EQ(Edited("<element type=\"UIButton\" name=\"Play\" text=\"Go\" />", [](XmlTextDocument& d) { d.Root().Set("type", "UIElement"); }),
                  "<element type=\"UIElement\" name=\"Play\" text=\"Go\" />");
    }

    TEST(XmlTextDocumentTest, RenameChangesBothTags) {
        EXPECT_EQ(Edited("<a x='1'>t</a >", [](XmlTextDocument& d) { d.Root().Rename("b"); }), "<b x='1'>t</b >");
    }

    // ---- children -------------------------------------------------------------------------------------------------------------

    TEST(XmlTextDocumentTest, AddChildTakesTheIndentationOfItsSiblings) {
        EXPECT_EQ(Edited(kNested, [](XmlTextDocument& d) { Add(P(d), "<c x=\"1\"/>"); }), "<?xml version=\"1.0\"?>\n<r>\n  <p>\n    <a/>\n    <b/>\n    <c x=\"1\"/>\n  </p>\n</r>\n");
        EXPECT_EQ(Edited(kNested, [](XmlTextDocument& d) { Add(P(d), "<c/>", 0); }), "<?xml version=\"1.0\"?>\n<r>\n  <p>\n    <c/>\n    <a/>\n    <b/>\n  </p>\n</r>\n");
        EXPECT_EQ(Edited(kNested, [](XmlTextDocument& d) { Add(P(d), "<c/>", 1); }), "<?xml version=\"1.0\"?>\n<r>\n  <p>\n    <a/>\n    <c/>\n    <b/>\n  </p>\n</r>\n");
        EXPECT_EQ(Edited(kNested, [](XmlTextDocument& d) { Add(P(d), "<c/>", 2); }), "<?xml version=\"1.0\"?>\n<r>\n  <p>\n    <a/>\n    <b/>\n    <c/>\n  </p>\n</r>\n");
    }

    TEST(XmlTextDocumentTest, AddChildToAParentWithoutChildrenGoesOneLevelDeeper) {
        const auto add = [](XmlTextDocument& d) { Add(P(d), "<c/>"); };
        EXPECT_EQ(Edited("<r>\n    <p>\n    </p>\n</r>\n", add), "<r>\n    <p>\n        <c/>\n    </p>\n</r>\n");
        EXPECT_EQ(Edited("<r>\n\t<p></p>\n</r>\n", add), "<r>\n\t<p>\n\t\t<c/>\n\t</p>\n</r>\n");
        EXPECT_EQ(Edited("<r>\n  <p>text</p>\n</r>\n", add), "<r>\n  <p>text\n    <c/>\n  </p>\n</r>\n");
    }

    TEST(XmlTextDocumentTest, AddChildOpensASelfClosingParent) {
        EXPECT_EQ(Edited("<r>\n  <p a=\"1\" />\n</r>\n", [](XmlTextDocument& d) { Add(P(d), "<c/>"); }), "<r>\n  <p a=\"1\">\n    <c/>\n  </p>\n</r>\n");
        EXPECT_EQ(Edited("<r/>", [](XmlTextDocument& d) { Add(d.Root(), "<c/>"); }), "<r>\n  <c/>\n</r>");
    }

    TEST(XmlTextDocumentTest, AddChildGoesAfterATrailingCommentAndKeepsTheComments) {
        const auto add = [](XmlTextDocument& d) { Add(d.Root(), "<b/>"); };
        EXPECT_EQ(Edited("<p>\n  <a/>\n  <!-- last -->\n</p>\n", add), "<p>\n  <a/>\n  <!-- last -->\n  <b/>\n</p>\n");
        EXPECT_EQ(Edited("<p>\n  <!-- only -->\n</p>\n", add), "<p>\n  <!-- only -->\n  <b/>\n</p>\n");
    }

    TEST(XmlTextDocumentTest, AddChildToAnInlineParentStaysInline) {
        EXPECT_EQ(Edited("<p><a/></p>", [](XmlTextDocument& d) { Add(d.Root(), "<b/>"); }), "<p><a/><b/></p>");
        EXPECT_EQ(Edited("<p><a/></p>", [](XmlTextDocument& d) { Add(d.Root(), "<b/>", 0); }), "<p><b/><a/></p>");
    }

    TEST(XmlTextDocumentTest, AddChildUsesTheLineEndingAndTheUnitOfTheFile) {
        EXPECT_EQ(Edited("<r>\r\n\t<p>\r\n\t</p>\r\n</r>\r\n", [](XmlTextDocument& d) { Add(P(d), "<c/>"); }), "<r>\r\n\t<p>\r\n\t\t<c/>\r\n\t</p>\r\n</r>\r\n");
        EXPECT_EQ(Edited("<r>\r\n  <p/>\r\n</r>\r\n", [](XmlTextDocument& d) { Add(P(d), "<c>\n  <d/>\r\n</c>"); }), "<r>\r\n  <p>\r\n    <c>\r\n      <d/>\r\n    </c>\r\n  </p>\r\n</r>\r\n");
    }

    TEST(XmlTextDocumentTest, AddChildExpandsACompactFragmentAndIndentsAMultiLineOne) {
        const StringView text = "<r>\n  <p>\n    <a/>\n  </p>\n</r>\n";
        EXPECT_EQ(Edited(text, [](XmlTextDocument& d) { Add(P(d), "<e t=\"1\"><cs><c a=\"1\"/><c a=\"2\"/></cs></e>"); }),
                  "<r>\n  <p>\n    <a/>\n    <e t=\"1\">\n      <cs>\n        <c a=\"1\"/>\n        <c a=\"2\"/>\n      </cs>\n    </e>\n  </p>\n</r>\n");
        EXPECT_EQ(Edited(text, [](XmlTextDocument& d) { Add(P(d), "<e>\n  <c/>\n</e>", 0); }), "<r>\n  <p>\n    <e>\n      <c/>\n    </e>\n    <a/>\n  </p>\n</r>\n");
        EXPECT_EQ(Edited(text, [](XmlTextDocument& d) { Add(P(d), "<e><c/></e>", std::nullopt, false); }), "<r>\n  <p>\n    <a/>\n    <e><c/></e>\n  </p>\n</r>\n");
    }

    TEST(XmlTextDocumentTest, AddChildReturnsTheAttachedElement) {
        auto document = Parsed("<r>\n  <a/>\n</r>");
        ASSERT_TRUE(document);
        const auto added = document->Root().AddChild("<c x=\"1\"/>");
        ASSERT_TRUE(added.has_value());
        XmlTextElement& c = **added;
        EXPECT_EQ(c.Parent(), &document->Root());
        EXPECT_EQ(Require(c.Get("x")), "1");
        EXPECT_EQ(c.Line(), 0u);
        c.Set("y", "2");
        EXPECT_EQ(document->ToText(), "<r>\n  <a/>\n  <c x=\"1\" y=\"2\"/>\n</r>");
    }

    TEST(XmlTextDocumentTest, AddChildRefusesBadFragmentsAndPositionsAndChangesNothing) {
        const StringView text = "<r><a/></r>";
        auto document = Parsed(text);
        ASSERT_TRUE(document);
        EXPECT_FALSE(document->Root().AddChild("<a/><b/>").has_value());
        EXPECT_FALSE(document->Root().AddChild("text").has_value());
        EXPECT_FALSE(document->Root().AddChild("<b/>", 2).has_value());
        EXPECT_FALSE(ChildOf(document->Root(), "a").AddChild("<b").has_value());
        EXPECT_EQ(document->ToText(), String(text));
    }

    TEST(XmlTextDocumentTest, AnEditThatWouldPassTheDepthLimitIsRefused) {
        const String text = Nested(ReaderLimits::kMaxXmlNesting);
        auto document = Parsed(text);
        ASSERT_TRUE(document);
        XmlTextElement& deepest = *document->Root().Descendants().back();
        EXPECT_FALSE(deepest.AddChild("<b/>").has_value());
        ASSERT_NE(deepest.Parent(), nullptr);
        XmlTextElement& above = *deepest.Parent();
        EXPECT_FALSE(above.AddChild("<b><c/></b>").has_value());
        const String fragments[] = {"<b/>", "<b><c/></b>"};
        EXPECT_FALSE(above.ReplaceChildren(fragments).has_value());
        EXPECT_EQ(document->ToText(), text);
        EXPECT_TRUE(above.AddChild("<b/>").has_value());
        EXPECT_TRUE(XmlTextDocument::Parse(document->ToText()).has_value());
    }

    TEST(XmlTextDocumentTest, RemoveChildTakesItsLineWithIt) {
        const auto remove = [](StringView text, StringView name) { return Edited(text, [&](XmlTextDocument& d) { EXPECT_TRUE(d.Root().RemoveChild(ChildOf(d.Root(), name))); }); };
        const StringView text = "<p>\n  <a/>\n  <b/>\n  <c/>\n</p>\n";
        EXPECT_EQ(remove(text, "b"), "<p>\n  <a/>\n  <c/>\n</p>\n");
        EXPECT_EQ(remove(text, "a"), "<p>\n  <b/>\n  <c/>\n</p>\n");
        EXPECT_EQ(remove(text, "c"), "<p>\n  <a/>\n  <b/>\n</p>\n");
        EXPECT_EQ(remove("<p><a/><b/></p>", "a"), "<p><b/></p>");
        EXPECT_EQ(remove("<p>\n  <!-- k -->\n  <a/>\n</p>\n", "a"), "<p>\n  <!-- k -->\n</p>\n");
    }

    TEST(XmlTextDocumentTest, RemovingTheOnlyChildLeavesTheClosingIndentation) {
        EXPECT_EQ(Edited("<r>\n  <p>\n    <a/>\n  </p>\n</r>\n", [](XmlTextDocument& d) { P(d).RemoveChild(ChildOf(P(d), "a")); }), "<r>\n  <p>\n  </p>\n</r>\n");
    }

    TEST(XmlTextDocumentTest, ReplaceChildrenReplacesEverythingAndLaysOutTheNewOnes) {
        const auto replace = [](StringView text, Span<const String> fragments) { return Edited(text, [&](XmlTextDocument& d) { EXPECT_TRUE(P(d).ReplaceChildren(fragments).has_value()); }); };
        const StringView text = "<r>\n  <p>\n    <!-- old -->\n    <a/>\n    text\n  </p>\n</r>\n";
        const String two[] = {"<x n=\"1\"/>", "<y><z/></y>"};
        EXPECT_EQ(replace(text, two), "<r>\n  <p>\n    <x n=\"1\"/>\n    <y>\n      <z/>\n    </y>\n  </p>\n</r>\n");
        EXPECT_EQ(replace(text, {}), "<r>\n  <p />\n</r>\n");
        const String one[] = {"<x/>"};
        EXPECT_EQ(replace("<r>\n  <p k=\"1\"/>\n</r>\n", one), "<r>\n  <p k=\"1\">\n    <x/>\n  </p>\n</r>\n");
    }

    TEST(XmlTextDocumentTest, ARemovedChildIsDetachedAndDescendantsAreASnapshot) {
        auto document = Parsed("<r>\n  <a/>\n  <b/>\n</r>");
        ASSERT_TRUE(document);
        XmlTextElement& root = document->Root();
        XmlTextElement& a = ChildOf(root, "a");
        String seen;
        for (XmlTextElement* element : root.Descendants()) {
            seen += element->Name();
            if (element == &root) {
                EXPECT_TRUE(root.RemoveChild(a));
            }
        }
        EXPECT_EQ(seen, "rab");
        EXPECT_EQ(a.Parent(), nullptr);
        EXPECT_FALSE(root.RemoveChild(a));
        EXPECT_EQ(document->ToText(), "<r>\n  <b/>\n</r>");
    }

    TEST(XmlTextDocumentTest, AnEditSessionOnASceneShapedFile) {
        const StringView text = "<?xml version=\"1.0\"?>\n<SceneManager>\n  <scenes>\n    <!-- The first screen. -->\n    <scene\n      type=\"Scene\"\n"
                                "      name=\"MainMenu\">\n      <nodes>\n        <node name=\"Menu\">\n          <element type=\"UIButton\" name=\"Play\" text=\"Play\" />\n"
                                "        </node>\n      </nodes>\n    </scene>\n  </scenes>\n</SceneManager>\n";
        const String edited = Edited(text, [](XmlTextDocument& d) {
            d.Root().Set("contentVersion", "2");
            const Vector<XmlTextElement*> buttons = d.Root().FindAll([](const XmlTextElement& e) { return e.Get("type") == String("UIButton"); });
            ASSERT_EQ(buttons.size(), 1u);
            XmlTextElement& button = *buttons.front();
            button.Set("type", "UIElement");
            button.Remove("text");
            Add(button, "<components><component type=\"UITextComponent\" text=\"Play\"/></components>");
        });
        EXPECT_EQ(edited, "<?xml version=\"1.0\"?>\n<SceneManager contentVersion=\"2\">\n  <scenes>\n    <!-- The first screen. -->\n    <scene\n      type=\"Scene\"\n"
                          "      name=\"MainMenu\">\n      <nodes>\n        <node name=\"Menu\">\n          <element type=\"UIElement\" name=\"Play\">\n"
                          "            <components>\n              <component type=\"UITextComponent\" text=\"Play\"/>\n            </components>\n"
                          "          </element>\n        </node>\n      </nodes>\n    </scene>\n  </scenes>\n</SceneManager>\n");
    }

}  // namespace BECore::Tests
