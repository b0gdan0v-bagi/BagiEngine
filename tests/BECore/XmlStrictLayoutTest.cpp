// XmlDeserializer under strict layout: what a read would pass over in silence is an error with a line, and without the mode nothing changes.

#include <BECore/Config/XmlLineIndex.h>
#include <BECore/Config/XmlNode.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/XmlDiagnosticsTest.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Fuzz/FuzzProbeAccess.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// One line per error: `line|path|message`
        String Errors(const IDeserializer& reader) {
            String text;
            for (const DeserializeError& error : reader.GetErrors()) {
                AppendFormat(text, "{}|{}|{}\n", error.line, error.path, error.errorMessage);
            }
            return text;
        }

        XmlDeserializer LoadStrict(StringView xml) {
            XmlDeserializer reader;
            reader.SetStrictLayout(true);
            EXPECT_TRUE(reader.LoadFromString(xml));
            return reader;
        }

        /// What a document that is only loaded and finished reports: the faults of its root and around it
        String RootErrors(StringView xml) {
            XmlDeserializer reader = LoadStrict(xml);
            reader.FinishLoad();
            return Errors(reader);
        }

        void OpenAndClose(IDeserializer& reader, StringView name) {
            ASSERT_TRUE(reader.BeginObject(name));
            reader.EndObject();
        }

        /// Enters the array @p name and every element of it, reading nothing
        void WalkArray(IDeserializer& reader, StringView name, StringView elementName) {
            size_t count = 0;
            ASSERT_TRUE(reader.BeginArray(name, elementName, count));
            for (size_t i = 0; i < count; ++i) {
                ASSERT_TRUE(reader.BeginArrayElement());
                reader.EndArrayElement();
            }
            reader.EndArray();
        }

    }  // namespace

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlStrictLayoutTest, OffByDefaultEveryFaultLoadsInSilence) {
        XmlDeserializer reader;
        EXPECT_FALSE(reader.IsStrictLayout());
        ASSERT_TRUE(reader.LoadFromString("<root a=\"1\" a=\"2\">stray<obj/><obj/><value>1<!-- c -->2<b/></value></root>\n<second/>tail"));

        int32_t number = 0;
        EXPECT_TRUE(reader.ReadAttribute("a", number));
        EXPECT_EQ(number, 1);
        OpenAndClose(reader, "obj");
        String value;
        EXPECT_TRUE(reader.Read("value", value));
        EXPECT_EQ(value, String("1"));
        reader.FinishLoad();
        EXPECT_FALSE(reader.HasErrors()) << Errors(reader).c_str();

        EXPECT_FALSE(reader.Read("absent", number));
        EXPECT_EQ(Errors(reader), String("0|absent|Element not found\n"));
        reader.ClearErrors();
        EXPECT_FALSE(reader.LoadFromString("<root>\n<open>\n</root>"));
        EXPECT_EQ(Errors(reader), String("0||Failed to parse XML string\n"));
    }
#pragma GCC diagnostic pop

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlStrictLayoutTest, ARepeatedAttributeIsAnErrorInEveryKindOfScope) {
        XmlDeserializer reader = LoadStrict("<root a=\"1\" z=\"0\" a=\"2\" a=\"3\">\n"
                                            "  <obj b=\"1\" b=\"2\"/>\n"
                                            "  <list>\n"
                                            "    <item c=\"1\" c=\"2\"/>\n"
                                            "  </list>\n"
                                            "  <text d=\"1\" d=\"2\">5</text>\n"
                                            "</root>");
        OpenAndClose(reader, "obj");
        WalkArray(reader, "list", "item");
        int32_t number = 0;
        EXPECT_TRUE(reader.Read("text", number));
        EXPECT_EQ(number, 5);
        reader.FinishLoad();

        EXPECT_EQ(Errors(reader), String("2|obj.b|Repeated attribute 'b'\n"
                                         "4|list[0].c|Repeated attribute 'c'\n"
                                         "6|text.d|Repeated attribute 'd'\n"
                                         "1|a|Repeated attribute 'a'\n"));
    }
#pragma GCC diagnostic pop

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlStrictLayoutTest, ASecondElementOfAnAskedNameIsOneError) {
        XmlDeserializer reader = LoadStrict("<root>\n"
                                            "<read/>\n"
                                            "<read/>\n"
                                            "<object/>\n"
                                            "<object/>\n"
                                            "<array/>\n"
                                            "<array/>\n"
                                            "<key/>\n"
                                            "<key/>\n"
                                            "<key/>\n"
                                            "<unasked/>\n"
                                            "<unasked/>\n"
                                            "</root>");
        int32_t number = 0;
        reader.Read("read", number);
        OpenAndClose(reader, "object");
        OpenAndClose(reader, "object");
        WalkArray(reader, "array", "item");
        EXPECT_TRUE(reader.HasKey("key"));
        EXPECT_TRUE(reader.HasKey("key"));
        reader.FinishLoad();
        reader.FinishLoad();

        EXPECT_EQ(Errors(reader), String("3|read|Repeated element 'read'\n"
                                         "5|object|Repeated element 'object'\n"
                                         "7|array|Repeated element 'array'\n"
                                         "9|key|Repeated element 'key'\n"));
    }
#pragma GCC diagnostic pop

    TEST(XmlStrictLayoutTest, ItemsOfArraysKnownKeysBlanksAndCommentsAreNoFault) {
        XmlDeserializer reader = LoadStrict("<?xml version=\"1.0\"?>\n"
                                            "<!-- before -->\n"
                                            "<root>\n"
                                            "  <generic><item/><item/><other/><other/></generic>\n"
                                            "  <named><thing/><thing/><note/><note/></named>\n"
                                            "  <hand/><hand/>\n"
                                            "  <!-- between --><?pi between?>\n"
                                            "  <blank><![CDATA[   ]]>&#32;</blank>\n"
                                            "</root>\n"
                                            "<!-- after -->\n");
        WalkArray(reader, "generic", kGenericElementName);
        WalkArray(reader, "named", "thing");
        reader.NoteKnownKey("hand");
        OpenAndClose(reader, "blank");
        reader.FinishLoad();
        EXPECT_FALSE(reader.HasErrors()) << Errors(reader).c_str();
    }

    TEST(XmlStrictLayoutTest, AKnownKeyThatIsAlsoReadMayBeThereOnce) {
        XmlDeserializer reader = LoadStrict("<root><hand/><hand/></root>");
        reader.NoteKnownKey("hand");
        OpenAndClose(reader, "hand");
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("1|hand|Repeated element 'hand'\n"));
    }

    TEST(XmlStrictLayoutTest, ATextBetweenTheElementsIsAnErrorOfItsScope) {
        XmlDeserializer reader = LoadStrict("<root>\n"
                                            "  stray\n"
                                            "  <obj><![CDATA[x]]></obj>\n"
                                            "  <list>y<item/></list>\n"
                                            "  <elements><item><a/>z</item></elements>\n"
                                            "  <leaf>5</leaf>\n"
                                            "</root>");
        OpenAndClose(reader, "obj");
        WalkArray(reader, "list", "item");
        WalkArray(reader, "elements", "item");
        OpenAndClose(reader, "leaf");
        reader.FinishLoad();

        EXPECT_EQ(Errors(reader), String("3|obj|Text between the elements is not read\n"
                                         "4|list|Text between the elements is not read\n"
                                         "5|elements[0]|Text between the elements is not read\n"
                                         "6|leaf|Text between the elements is not read\n"
                                         "2||Text between the elements is not read\n"));
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlStrictLayoutTest, AReadElementHoldsOneText) {
        XmlDeserializer reader = LoadStrict("<root>\n"
                                            "<split>1<!-- x -->\n"
                                            "2</split>\n"
                                            "<inner>1<b/></inner>\n"
                                            "<section>ab<![CDATA[]]></section>\n"
                                            "<fine><!-- before -->3<!-- after --></fine>\n"
                                            "</root>");
        String text;
        EXPECT_TRUE(reader.Read("split", text));
        EXPECT_EQ(text, String("1"));
        int32_t number = 0;
        EXPECT_TRUE(reader.Read("inner", number));
        EXPECT_EQ(number, 1);
        PoolString name;
        EXPECT_TRUE(reader.Read("section", name));
        EXPECT_EQ(name, "ab"_intern);
        EXPECT_TRUE(reader.Read("fine", number));
        EXPECT_EQ(number, 3);
        reader.FinishLoad();

        EXPECT_EQ(Errors(reader), String("3|split|Text after the first part of a value is not read\n"
                                         "4|inner|Element 'b' inside a value is not read\n"
                                         "5|section|Text after the first part of a value is not read\n"));
    }
#pragma GCC diagnostic pop

    TEST(XmlStrictLayoutTest, ADocumentIsOneElementAndNothingAroundIt) {
        EXPECT_EQ(RootErrors("<a/>\n<b/>\n<c/>"), String("2||More than one root element: 'b'\n"));
        EXPECT_EQ(RootErrors("x\n<a/>"), String("1||Text outside the root element\n"));
        EXPECT_EQ(RootErrors("<a/>\n\ny\n"), String("3||Text outside the root element\n"));
        EXPECT_EQ(RootErrors("<a/>\n<![CDATA[y]]>"), String("2||Text outside the root element\n"));
        // A text of one byte that ends the document
        EXPECT_EQ(RootErrors("<a/>x"), String("1||Text outside the root element\n"));
        EXPECT_EQ(RootErrors("<a></a>\n"), String());
    }

    TEST(XmlStrictLayoutTest, ATextThatDoesNotLoadWithoutTheModeDoesNotLoadUnderIt) {
        XmlDeserializer reader;
        reader.SetStrictLayout(true);
        for (const StringView text : {StringView(""), StringView("  \n"), StringView("text"), StringView("<a/><"), StringView("<a/>x<"), StringView("<a/>x<\0", 7), StringView("<a></a")}) {
            XmlDeserializer lenient;
            EXPECT_FALSE(lenient.LoadFromString(text)) << String(text.data(), text.size()).c_str();
            reader.ClearErrors();
            EXPECT_FALSE(reader.LoadFromString(text)) << String(text.data(), text.size()).c_str();
            EXPECT_TRUE(reader.HasErrors());
            int32_t number = 0;
            EXPECT_FALSE(reader.ReadAttribute("a", number));
        }
        reader.ClearErrors();
        EXPECT_FALSE(reader.LoadFromString("<root>\n<open>\n</root>"));
        EXPECT_EQ(Errors(reader), String("3||Failed to parse XML string\n"));
    }

    TEST(XmlStrictLayoutTest, ASkippedScopeExcusesNoFaultOfTheLayout) {
        XmlDeserializer reader;
        reader.SetStrictLayout(true);
        reader.SetDiagnostics(DiagnosticsMode::Error);
        ASSERT_TRUE(reader.LoadFromString("<root><off enabled=\"false\" enabled=\"true\" typo=\"1\">text</off></root>"));
        // Twice, as a Value<T> opens an element again: each fault is recorded once
        for (int32_t i = 0; i < 2; ++i) {
            ASSERT_TRUE(reader.BeginObject("off"));
            reader.SkipScope();
            reader.EndObject();
        }
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("1|off.enabled|Repeated attribute 'enabled'\n"
                                         "1|off|Text between the elements is not read\n"));
    }

    TEST(XmlStrictLayoutTest, TheModeStandsBesideTheDiagnostics) {
        for (const DiagnosticsMode mode : {DiagnosticsMode::Off, DiagnosticsMode::Warn, DiagnosticsMode::Error}) {
            XmlDeserializer reader;
            reader.SetStrictLayout(true);
            reader.SetDiagnostics(mode);
            ASSERT_TRUE(reader.LoadFromString("<root a=\"1\" a=\"2\" b=\"3\"/>"));
            int32_t number = 0;
            reader.ReadAttribute("a", number);
            reader.FinishLoad();
            const char* const unknown = mode == DiagnosticsMode::Error ? "1|b|Unknown attribute 'b'\n" : "";
            EXPECT_EQ(Errors(reader), Format("1|a|Repeated attribute 'a'\n{}", unknown)) << static_cast<int>(mode);
            EXPECT_EQ(reader.GetWarnings().size(), mode == DiagnosticsMode::Warn ? 1u : 0u);
        }
    }

    TEST(XmlStrictLayoutTest, ALineIsThatOfTheSourceWithItsLineEndsAndReferences) {
        XmlDeserializer reader = LoadStrict("<root>\r\n"
                                            "  <obj>\r\n"
                                            "\r\n"
                                            "\r\n"
                                            "    stray\r\n"
                                            "  </obj>\r\n"
                                            "  <referred>&#10;&#10;x</referred>\r\n"
                                            "</root>");
        OpenAndClose(reader, "obj");
        OpenAndClose(reader, "referred");
        EXPECT_EQ(Errors(reader), String("5|obj|Text between the elements is not read\n"
                                         "7|referred|Text between the elements is not read\n"));
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlStrictLayoutTest, EveryErrorOfTheLoadHasTheLineOfTheElementItIsReadIn) {
        XmlDeserializer reader;
        reader.SetStrictLayout(true);
        reader.SetStrictValues(true);
        reader.SetDiagnostics(DiagnosticsMode::Error);
        ASSERT_TRUE(reader.LoadFromString("<root>\n\n<n count=\"x\"/>\n</root>"));
        ASSERT_TRUE(reader.BeginObject("n"));
        int32_t number = 0;
        EXPECT_FALSE(reader.ReadAttribute("count", number));
        reader.ReportFinding("needed", "Required value is missing");
        reader.EndObject();
        EXPECT_FALSE(reader.Read("absent", number));
        EXPECT_EQ(Errors(reader), String("3|n.count|Invalid integer value 'x'\n"
                                         "3|n.needed|Required value is missing\n"
                                         "1|absent|Element not found\n"));
    }
#pragma GCC diagnostic pop

    TEST(XmlStrictLayoutTest, AFileHasItsLinesWhenItIsUtf8) {
        const TestTempFolder folder("XmlStrictLayout");
        XmlDeserializer reader;
        reader.SetStrictLayout(true);

        ASSERT_TRUE(reader.LoadFromFile(Path(folder.Write("utf8.xml", "\xef\xbb\xbf<root>\n<a x=\"1\" x=\"2\"/>\n</root>tail"))));
        OpenAndClose(reader, "a");
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("2|a.x|Repeated attribute 'x'\n"
                                         "3||Text outside the root element\n"));

        reader.ClearErrors();
        ASSERT_TRUE(reader.LoadFromFile(Path(folder.Write("latin1.xml", "<?xml version=\"1.0\" encoding=\"latin1\"?>\n<root a=\"1\" a=\"2\"/>\n"))));
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("0|a|Repeated attribute 'a'\n"));

        reader.ClearErrors();
        EXPECT_FALSE(reader.LoadFromFile(Path(folder.Write("broken.xml", "<root>\n<open>\n</root>"))));
        EXPECT_EQ(Errors(reader), String("3||Failed to parse XML file\n"));
    }

    TEST(XmlStrictLayoutTest, ANodeOfTheCallerHasTheLinesTheCallerLends) {
        constexpr StringView kText = "<root>\n<inner a=\"1\" a=\"2\"/>\n<inner/>\n</root>\n<second/>";
        pugi::xml_document document;
        ASSERT_TRUE(document.load_buffer(kText.data(), kText.size()));
        const XmlLineIndex lines(kText);

        XmlDeserializer first = LoadStrict("<own>\n\n\n\n\n<x/></own>");
        ASSERT_TRUE(first.LoadFromXmlNode(XmlNode{document.document_element()}, &lines));
        // A moved reader keeps the lines it borrows
        XmlDeserializer reader = eastl::move(first);
        OpenAndClose(reader, "inner");
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("2|inner.a|Repeated attribute 'a'\n"
                                         "5||More than one root element: 'second'\n"
                                         "3|inner|Repeated element 'inner'\n"));

        // Without an index there is no line, and the one of the load before is gone. A nested node has no document around it to check
        reader.ClearErrors();
        ASSERT_TRUE(reader.LoadFromXmlNode(XmlNode{document.document_element().child("inner")}));
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("0|a|Repeated attribute 'a'\n"));

        // A copied node has no offset in the text
        pugi::xml_document copy;
        copy.append_copy(document.document_element());
        reader.ClearErrors();
        ASSERT_TRUE(reader.LoadFromXmlNode(XmlNode{copy.document_element()}, &lines));
        OpenAndClose(reader, "inner");
        EXPECT_EQ(Errors(reader), String("0|inner.a|Repeated attribute 'a'\n"));

        reader.ClearErrors();
        ASSERT_TRUE(reader.LoadFromString("<root a=\"1\" a=\"2\"/>"));
        reader.FinishLoad();
        EXPECT_EQ(Errors(reader), String("1|a|Repeated attribute 'a'\n"));
    }

    TEST(XmlStrictLayoutTest, WhatTheSerializerWritesHasNoFault) {
        const Fuzz::ProbeState state = Fuzz::MakeFilledProbe();
        const Fuzz::ProbeShapes shapes = Fuzz::MakeFilledShapes();
        XmlDiagnosticsTestData::Holder holder;
        holder.leaves.resize(2);
        holder.table[1].leafValue = 1;
        holder.table[2].leafValue = 2;
        holder.probes.push_back(New<XmlDiagnosticsTestData::DiagProbeReads>());
        holder.probes.push_back(New<XmlDiagnosticsTestData::DiagProbeReads>());

        XmlSerializer writer;
        ASSERT_TRUE(writer.BeginObject("state"));
        state.Serialize(writer);
        writer.EndObject();
        ASSERT_TRUE(writer.BeginObject("shapes"));
        shapes.Serialize(writer);
        writer.EndObject();
        ASSERT_TRUE(writer.BeginObject("holder"));
        holder.Serialize(writer);
        writer.EndObject();

        XmlDeserializer reader;
        reader.SetStrictLayout(true);
        ASSERT_TRUE(reader.LoadFromString(writer.SaveToString()));
        Fuzz::ProbeState readState;
        ASSERT_TRUE(reader.BeginObject("state"));
        readState.Deserialize(reader);
        reader.EndObject();
        Fuzz::ProbeShapes readShapes;
        ASSERT_TRUE(reader.BeginObject("shapes"));
        readShapes.Deserialize(reader);
        reader.EndObject();
        XmlDiagnosticsTestData::Holder readHolder;
        ASSERT_TRUE(reader.BeginObject("holder"));
        readHolder.Deserialize(reader);
        reader.EndObject();
        reader.FinishLoad();

        EXPECT_FALSE(reader.HasErrors()) << Errors(reader).c_str();
        EXPECT_EQ(readHolder.probes.size(), 2u);
        EXPECT_EQ(Fuzz::DigestProbe(readState), Fuzz::DigestProbe(state));
    }

}  // namespace BECore::Tests
