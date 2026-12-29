// The limits of the readers (Reflection/ReaderLimits.h): what a deserializer refuses with an error instead of allocating or recursing for it.
// The regression seeds of these limits are tests/Fuzz/corpus/*/fix-*.

#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <Common/BinaryStreamBuilder.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <Fuzz/FuzzProbeAccess.h>

namespace BECore::Tests {

    namespace {

        using Fuzz::ProbeState;

        /// "<a><a>...<a/>...</a></a>" nested @p depth deep
        String NestedXml(size_t depth, const char* tag) {
            String xml;
            for (size_t i = 0; i < depth; ++i) {
                xml += "<";
                xml += tag;
                xml += ">";
            }
            for (size_t i = 0; i < depth; ++i) {
                xml += "</";
                xml += tag;
                xml += ">";
            }
            return xml;
        }

        /// A <tree> of ProbeNode nested @p depth levels: every level is a `children` array with one `item`
        String NestedProbeTree(size_t depth) {
            String xml = "<root><tree id=\"1\">";
            for (size_t i = 0; i < depth; ++i) {
                xml += "<children><item id=\"2\">";
            }
            for (size_t i = 0; i < depth; ++i) {
                xml += "</item></children>";
            }
            xml += "</tree></root>";
            return xml;
        }

        size_t TreeDepth(const FuzzProbeData::ProbeNode& node) {
            size_t deepest = 0;
            for (const FuzzProbeData::ProbeNode& child : node.children) {
                deepest = std::max(deepest, TreeDepth(child));
            }
            return deepest + 1;
        }

        bool HasErrorContaining(const IDeserializer& reader, StringView part) {
            for (const DeserializeError& error : reader.GetErrors()) {
                if (StringView(error.errorMessage).find(part) != StringView::npos) {
                    return true;
                }
            }
            return false;
        }

        Path SparseFileOfSize(const char* stem, uintmax_t size) {
            const Path path = TestTempPath(stem);
            WriteFile(path, "x");
            ResizeFile(path, size);
            return path;
        }

    }  // namespace

    TEST(ReaderLimitsTest, XmlStringOverTheLimitIsRefused) {
        String big = "<root>";
        big.append(ReaderLimits::kMaxXmlDocumentBytes, ' ');
        big += "</root>";

        XmlDeserializer reader;
        EXPECT_FALSE(reader.LoadFromString(big));
        EXPECT_TRUE(HasErrorContaining(reader, "larger than the limit"));
    }

    TEST(ReaderLimitsTest, XmlFileThatIsNotARegularFileOrIsTooBigIsRefusedBeforeItIsRead) {
        XmlDeserializer folder;
        EXPECT_FALSE(folder.LoadFromFile(SystemTempDirectory()));
        EXPECT_TRUE(HasErrorContaining(folder, "not a regular file"));

        const Path big = SparseFileOfSize("BagiReaderLimitsTest_BigXml", ReaderLimits::kMaxXmlDocumentBytes + 1);
        XmlDeserializer reader;
        const bool loaded = reader.LoadFromFile(big);
        RemoveFileIfPresent(big);
        EXPECT_FALSE(loaded);
        EXPECT_TRUE(HasErrorContaining(reader, "larger than the limit"));

        // A missing file is not reported as one that does not parse
        XmlDeserializer missing;
        EXPECT_FALSE(missing.LoadFromFile(TestTempPath("BagiReaderLimitsTest_NoSuchXml")));
        EXPECT_TRUE(HasErrorContaining(missing, "XML file not found"));
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReaderLimitsTest, XmlRefusedLoadLeavesNothingReadable) {
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString("<root><a><b x=\"1\"/></a></root>"));
        ASSERT_TRUE(reader.BeginObject("a"));  // left open on purpose

        // The document is gone with its nodes, whether the new text does not parse or is too big
        EXPECT_FALSE(reader.LoadFromString("<"));
        int32_t value = 0;
        EXPECT_FALSE(reader.BeginObject("a"));
        EXPECT_FALSE(reader.ReadAttribute("x", value));
        EXPECT_FALSE(reader.BeginObject("b"));

        EXPECT_FALSE(reader.LoadFromFile(SystemTempDirectory()));
        EXPECT_FALSE(reader.BeginObject("a"));

        // A later load starts at the root again, with no open object left over
        reader.ClearErrors();
        ASSERT_TRUE(reader.LoadFromString("<root><a><b x=\"1\"/></a></root>"));
        EXPECT_TRUE(reader.BeginObject("a"));
        int32_t missing = 0;
        reader.Read("nothing", missing);
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_EQ(reader.GetErrors()[0].path, "a.nothing");
    }
#pragma GCC diagnostic pop

    TEST(ReaderLimitsTest, XmlTextIsUtf8WhateverItStartsWith) {
        // The first bytes of a UTF-16 and of a UTF-32 text: not decoded, and the view into the middle of a buffer is not read as words
        const char utf16[] = "\xFF\xFE<\0r\0/\0>\0";
        const char utf32[] = "\xFF\xFE\0\0<\0\0\0r\0\0\0/\0\0\0>\0\0\0";
        for (const StringView text : {StringView(utf16, sizeof(utf16) - 1), StringView(utf32, sizeof(utf32) - 1)}) {
            Vector<char> buffer(text.size() + 1);
            std::memcpy(buffer.data() + 1, text.data(), text.size());

            XmlDeserializer reader;
            EXPECT_FALSE(reader.LoadFromString(StringView(buffer.data() + 1, text.size())));
            EXPECT_TRUE(reader.HasErrors());
        }

        // A byte order mark of UTF-8 is not text
        XmlDeserializer withMark;
        EXPECT_TRUE(withMark.LoadFromString("\xEF\xBB\xBF<root a=\"1\"/>"));
    }

    TEST(ReaderLimitsTest, XmlNestingStopsAtTheLimit) {
        XmlDeserializer reader;
        const String xml = NestedXml(ReaderLimits::kMaxXmlNesting + 20, "a");
        ASSERT_TRUE(reader.LoadFromString(xml));

        // The root is the first entry of the stack
        size_t opened = 0;
        while (reader.BeginObject("a")) {
            ++opened;
        }
        EXPECT_EQ(opened, ReaderLimits::kMaxXmlNesting - 1);
        EXPECT_TRUE(HasErrorContaining(reader, "deeper than the limit"));
        for (size_t i = 0; i < opened; ++i) {
            reader.EndObject();
        }

        // Arrays count too: the array and its element are an entry each
        reader.ClearErrors();
        size_t arrays = 0;
        size_t count = 0;
        while (reader.BeginArray("a", "item", count) && reader.BeginArrayElement()) {
            ++arrays;
        }
        EXPECT_LE(arrays, ReaderLimits::kMaxXmlNesting / 2);
        EXPECT_TRUE(reader.HasErrors());
    }

    TEST(ReaderLimitsTest, XmlRecursiveTypeReadsDeepDocumentsWithoutRunningOutOfStack) {
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(NestedProbeTree(20000)));

        ProbeState state;
        state.Deserialize(reader);
        EXPECT_LE(TreeDepth(state.tree), ReaderLimits::kMaxXmlNesting);
        EXPECT_TRUE(reader.HasErrors());
    }

    TEST(ReaderLimitsTest, XmlArrayOverTheLimitIsRefused) {
        const auto listOf = [](size_t items) {
            String xml = "<root><list>";
            for (size_t i = 0; i < items; ++i) {
                xml += "<i/>";
            }
            xml += "</list></root>";
            return xml;
        };

        XmlDeserializer atLimit;
        ASSERT_TRUE(atLimit.LoadFromString(listOf(ReaderLimits::kMaxArrayElements)));
        size_t count = 0;
        EXPECT_TRUE(atLimit.BeginArray("list", "i", count));
        EXPECT_EQ(count, ReaderLimits::kMaxArrayElements);
        EXPECT_FALSE(atLimit.HasErrors());

        XmlDeserializer beyond;
        ASSERT_TRUE(beyond.LoadFromString(listOf(ReaderLimits::kMaxArrayElements + 1)));
        count = 7;
        EXPECT_FALSE(beyond.BeginArray("list", "i", count));
        EXPECT_EQ(count, 7u);
        EXPECT_TRUE(HasErrorContaining(beyond, "more elements than the limit"));
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReaderLimitsTest, XmlErrorsAreBoundedAndCut) {
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString("<root/>"));

        int32_t value = 0;
        const String longName(ReaderLimits::kMaxErrorTextBytes * 4, 'n');
        for (size_t i = 0; i < ReaderLimits::kMaxRecordedErrors * 4; ++i) {
            reader.Read(StringView(longName), value);
        }

        const auto& errors = reader.GetErrors();
        ASSERT_EQ(errors.size(), ReaderLimits::kMaxRecordedErrors);
        EXPECT_EQ(errors.front().path.size(), ReaderLimits::kMaxErrorTextBytes);
        EXPECT_EQ(errors.back().errorMessage, "Too many errors: the rest are not recorded");

        // ClearErrors starts the count again
        reader.ClearErrors();
        reader.Read("one", value);
        EXPECT_EQ(reader.GetErrors().size(), 1u);
    }
#pragma GCC diagnostic pop

    TEST(ReaderLimitsTest, XmlStrictErrorQuotesAShortPieceOfTheValue) {
        const String junk(1000, 'z');
        const String xml = Format("<root a=\"{}\"/>", junk);
        XmlDeserializer reader;
        reader.SetStrictValues(true);
        ASSERT_TRUE(reader.LoadFromString(xml));

        int32_t value = 0;
        EXPECT_FALSE(reader.ReadAttribute("a", value));
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        const StringView message = reader.GetErrors()[0].errorMessage;
        EXPECT_LT(message.size(), 100u);
        EXPECT_NE(message.find("..."), StringView::npos);
    }

    TEST(ReaderLimitsTest, AControlCharacterOfTheInputIsReplacedInAnErrorMessage) {
        // The enum accessor quotes the text it could not read; a control character must not reach a log line or a reply
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString("<root mode=\"Aus&#x7f;&#x1b;x\"/>"));
        DiagnosticsMode mode = DiagnosticsMode::Warn;
        EXPECT_FALSE(Ser::Load(reader, mode, "mode"));
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_EQ(reader.GetErrors()[0].errorMessage, "Invalid enum value: 'Aus??x'");
    }

    TEST(ReaderLimitsTest, ErrorTextsAreNotTakenIntoThePool) {
        // The value of a bad enum is data, not a name: the pool never frees, so an error text must not stay in it for good
        constexpr size_t kBadValues = 50;
        String xml = "<root";
        for (size_t i = 0; i < kBadValues; ++i) {
            AppendFormat(xml, " m{}=\"NoSuchMode_{}_x\"", i, i);
        }
        xml += "/>";
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(xml));

        const size_t before = PoolString::GetStats().stringCount;
        for (size_t i = 0; i < kBadValues; ++i) {
            DiagnosticsMode mode = DiagnosticsMode::Warn;
            EXPECT_FALSE(Ser::Load(reader, mode, Format("m{}", i)));
        }
        ASSERT_EQ(reader.GetErrors().size(), kBadValues);
        EXPECT_NE(reader.GetErrors()[7].errorMessage.find("NoSuchMode_7_x"), String::npos);
        // The field names "m<i>" are looked up by the test only; the pool may not take the bad values or the 50 messages
        EXPECT_LT(PoolString::GetStats().stringCount - before, kBadValues);
    }

    namespace {

        /// Distinct texts of exactly @p length bytes, so that no other test has put them into the pool
        String PoolStringText(char fill, size_t length) {
            return String(length, fill);
        }

    }  // namespace

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReaderLimitsTest, XmlPoolStringAtTheCapIsReadAndOneByteOverIsRefused) {
        const String atCap = PoolStringText('p', ReaderLimits::kMaxPoolStringBytes);
        const String overCap = PoolStringText('q', ReaderLimits::kMaxPoolStringBytes + 1);
        const String document = Format("<root attr=\"{0}\" tooLong=\"{1}\"><element>{0}</element><tooLongElement>{1}</tooLongElement></root>", atCap, overCap);
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(document));

        PoolString attribute;
        PoolString element;
        ASSERT_TRUE(reader.ReadAttribute("attr", attribute));
        ASSERT_TRUE(reader.Read("element", element));
        EXPECT_EQ(attribute.ToStringView(), StringView(atCap));
        EXPECT_EQ(element, attribute);
        EXPECT_FALSE(reader.HasErrors());

        const PoolString kept = "kept_by_a_refused_read"_intern;
        PoolString refusedAttribute = kept;
        PoolString refusedElement = kept;
        const size_t before = PoolString::GetStats().stringCount;
        EXPECT_FALSE(reader.ReadAttribute("tooLong", refusedAttribute));
        EXPECT_FALSE(reader.Read("tooLongElement", refusedElement));
        EXPECT_EQ(PoolString::GetStats().stringCount, before);
        EXPECT_EQ(refusedAttribute, kept);
        EXPECT_EQ(refusedElement, kept);

        ASSERT_EQ(reader.GetErrors().size(), 2u);
        EXPECT_EQ(reader.GetErrors()[0].path, "tooLong");
        EXPECT_NE(reader.GetErrors()[0].errorMessage.find("kMaxPoolStringBytes"), String::npos);
        EXPECT_NE(reader.GetErrors()[0].errorMessage.find(ToString(overCap.size())), String::npos);
        EXPECT_EQ(reader.GetErrors()[1].path, "tooLongElement");
    }

    TEST(ReaderLimitsTest, XmlStringOfAnyLengthIsNotAffectedByThePoolStringCap) {
        const String longText = PoolStringText('s', 4 * ReaderLimits::kMaxPoolStringBytes);
        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(Format("<root attr=\"{0}\"><element>{0}</element></root>", longText)));
        String attribute;
        String element;
        EXPECT_TRUE(reader.ReadAttribute("attr", attribute));
        EXPECT_TRUE(reader.Read("element", element));
        EXPECT_EQ(attribute, longText);
        EXPECT_EQ(element, longText);
        EXPECT_FALSE(reader.HasErrors());
    }
#pragma GCC diagnostic pop

    TEST(ReaderLimitsTest, BinaryPoolStringAtTheCapIsReadAndOneByteOverIsRefused) {
        const String atCap = PoolStringText('b', ReaderLimits::kMaxPoolStringBytes);
        const String overCap = PoolStringText('c', ReaderLimits::kMaxPoolStringBytes + 1);
        BinarySerializer writer;
        writer.WriteAttribute("attr", atCap);
        writer.WriteAttribute("tooLong", overCap);
        writer.WriteAttribute("element", atCap);
        writer.WriteAttribute("tooLongElement", overCap);
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(writer.GetData()));

        PoolString attribute;
        PoolString element;
        ASSERT_TRUE(reader.ReadAttribute("attr", attribute));
        ASSERT_TRUE(reader.ReadAttribute("element", element));
        EXPECT_EQ(attribute.ToStringView(), StringView(atCap));
        EXPECT_EQ(element, attribute);
        EXPECT_FALSE(reader.HasErrors());

        const PoolString kept = "kept_by_a_refused_binary_read"_intern;
        PoolString refusedAttribute = kept;
        PoolString refusedElement = kept;
        const size_t before = PoolString::GetStats().stringCount;
        EXPECT_FALSE(reader.ReadAttribute("tooLong", refusedAttribute));
        EXPECT_FALSE(reader.ReadAttribute("tooLongElement", refusedElement));
        EXPECT_EQ(PoolString::GetStats().stringCount, before);
        EXPECT_EQ(refusedAttribute, kept);
        EXPECT_EQ(refusedElement, kept);

        ASSERT_EQ(reader.GetErrors().size(), 2u);
        EXPECT_EQ(reader.GetErrors()[0].path, "tooLong");
        EXPECT_NE(reader.GetErrors()[0].errorMessage.find("kMaxPoolStringBytes"), String::npos);
        EXPECT_EQ(reader.GetErrors()[1].path, "tooLongElement");

        String text;
        EXPECT_TRUE(reader.ReadAttribute("tooLong", text));
        EXPECT_EQ(text, overCap);
    }

    TEST(ReaderLimitsTest, BinaryVersion3PoolStringAtTheCapIsReadAndAnInlineStringOneByteOverIsRefused) {
        namespace Streams = Tests::BinaryStreams;
        const String atCap = PoolStringText('d', ReaderLimits::kMaxPoolStringBytes);
        const String overCap = PoolStringText('e', ReaderLimits::kMaxPoolStringBytes + 1);
        // A section never holds a text over the cap: the writer puts it inline, and the reader refuses it when it is read into a PoolString
        Streams::Options options;
        options.version = BinaryFormat::PooledVersion;
        const Vector<uint8_t> bytes = Streams::Build({Streams::Pooled("pooled", atCap), Streams::Text("tooLong", overCap)}, options);
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(bytes));

        PoolString atTheCap;
        ASSERT_TRUE(reader.ReadAttribute("pooled", atTheCap));
        EXPECT_EQ(atTheCap.ToStringView(), StringView(atCap));

        const PoolString kept = "kept_by_a_refused_version3_read"_intern;
        PoolString refused = kept;
        const size_t before = PoolString::GetStats().stringCount;
        EXPECT_FALSE(reader.ReadAttribute("tooLong", refused));
        EXPECT_EQ(PoolString::GetStats().stringCount, before);
        EXPECT_EQ(refused, kept);
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_NE(reader.GetErrors()[0].errorMessage.find("kMaxPoolStringBytes"), String::npos);

        String text;
        EXPECT_TRUE(reader.ReadAttribute("tooLong", text));
        EXPECT_EQ(text, overCap);
    }

    TEST(ReaderLimitsTest, BinaryFileThatIsNotARegularFileOrIsTooBigIsRefusedBeforeItIsRead) {
        BinaryDeserializer folder;
        EXPECT_FALSE(folder.LoadFromFile(SystemTempDirectory()));
        EXPECT_TRUE(HasErrorContaining(folder, "not a regular file"));

        const Path big = SparseFileOfSize("BagiReaderLimitsTest_BigBinary", ReaderLimits::kMaxBinaryStreamBytes + 1);
        BinaryDeserializer reader;
        const bool loaded = reader.LoadFromFile(big);
        RemoveFileIfPresent(big);
        EXPECT_FALSE(loaded);
        EXPECT_TRUE(HasErrorContaining(reader, "larger than the limit"));
    }

    TEST(ReaderLimitsTest, BinaryBufferOverTheLimitIsRefused) {
        BinarySerializer writer;
        writer.WriteAttribute("a", int32_t{1});
        Vector<uint8_t> bytes = writer.GetData();
        bytes.resize(ReaderLimits::kMaxBinaryStreamBytes + 1);
        BinaryFormat::Store<uint32_t>(bytes.data() + BinaryFormat::PayloadSizeOffset, static_cast<uint32_t>(bytes.size() - BinaryFormat::HeaderSize));

        BinaryDeserializer reader;
        EXPECT_FALSE(reader.LoadFromBuffer(bytes));
        EXPECT_TRUE(HasErrorContaining(reader, "larger than the limit"));
    }

    TEST(ReaderLimitsTest, BinaryArrayOverTheLimitIsRefused) {
        const auto saveArray = [](size_t elements) {
            BinarySerializer writer;
            size_t count = elements;
            if (writer.BeginArray("list", "item", count)) {
                for (size_t i = 0; i < elements; ++i) {
                    writer.BeginArrayElement();
                    writer.EndArrayElement();
                }
                writer.EndArray();
            }
            return writer.GetData();
        };

        BinaryDeserializer atLimit;
        ASSERT_TRUE(atLimit.LoadFromBuffer(saveArray(ReaderLimits::kMaxArrayElements))) << (atLimit.GetErrors().empty() ? "" : atLimit.GetErrors()[0].errorMessage.c_str());
        size_t count = 0;
        EXPECT_TRUE(atLimit.BeginArray("list", "item", count));
        EXPECT_EQ(count, ReaderLimits::kMaxArrayElements);

        // Built by hand: a writer that learns to refuse a list it cannot read back must not take this refusal of the reader with it
        namespace Streams = Tests::BinaryStreams;
        const auto streamArray = [](size_t elements) { return Streams::Build({Streams::Array("list", Vector<Streams::Entry>(elements, Streams::Element({})))}); };

        BinaryDeserializer builtAtLimit;
        EXPECT_TRUE(builtAtLimit.LoadFromBuffer(streamArray(ReaderLimits::kMaxArrayElements)));

        BinaryDeserializer beyond;
        EXPECT_FALSE(beyond.LoadFromBuffer(streamArray(ReaderLimits::kMaxArrayElements + 1)));
        EXPECT_TRUE(HasErrorContaining(beyond, "more elements than the limit"));
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(ReaderLimitsTest, BinaryErrorsAreBounded) {
        BinarySerializer writer;
        writer.WriteAttribute("a", int32_t{1});
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(writer.GetData()));

        int32_t value = 0;
        for (size_t i = 0; i < ReaderLimits::kMaxRecordedErrors * 4; ++i) {
            reader.Read("missing", value);
        }
        ASSERT_EQ(reader.GetErrors().size(), ReaderLimits::kMaxRecordedErrors);
        EXPECT_EQ(reader.GetErrors().back().errorMessage, "Too many errors: the rest are not recorded");
    }

    TEST(ReaderLimitsTest, BinaryRefusedLoadForgetsTheOpenObjects) {
        BinarySerializer writer;
        if (writer.BeginObject("a")) {
            writer.WriteAttribute("x", int32_t{1});
            writer.EndObject();
        }
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(writer.GetData()));
        ASSERT_TRUE(reader.BeginObject("a"));  // left open on purpose

        EXPECT_FALSE(reader.LoadFromBuffer(nullptr, 0));
        ASSERT_TRUE(reader.LoadFromBuffer(writer.GetData()));
        reader.ClearErrors();
        int32_t value = 0;
        reader.Read("nothing", value);
        ASSERT_EQ(reader.GetErrors().size(), 1u);
        EXPECT_EQ(reader.GetErrors()[0].path, "nothing");
    }
#pragma GCC diagnostic pop

}  // namespace BECore::Tests
