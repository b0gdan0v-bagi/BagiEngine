#include <BECore/File/Path.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(XmlFileTest, AFileWithANonAsciiNameIsSavedAndReadBack) {
        TestTempFolder folder("XmlFileTest");
        const Path directory = Path(folder.PathOf("")) / "caf\xC3\xA9";
        ASSERT_TRUE(CreateDirectories(directory).has_value());
        const Path file = directory / "Conf\xC3\xA9.xml";

        XmlSerializer serializer;
        ASSERT_TRUE(serializer.BeginObject("doc"));
        serializer.WriteAttribute("value", int32_t{7});
        serializer.EndObject();
        ASSERT_TRUE(serializer.SaveToFile(file));

        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromFile(file));
        ASSERT_TRUE(deserializer.BeginObject("doc"));
        int32_t value = 0;
        EXPECT_TRUE(deserializer.ReadAttribute("value", value));
        EXPECT_EQ(value, 7);
    }

// The element form is the subject here
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(XmlFileTest, ATextWithANulByteIsNotedAndNoFileIsWrittenOfIt) {
        TestTempFolder folder("XmlFileTest");
        const Path file(folder.Write("kept.xml", "<root><doc name=\"old\"/></root>"));
        const StringView cut("a\0b", 3);

        XmlSerializer whole;
        whole.WriteAttribute("name", StringView("a b"));
        EXPECT_FALSE(whole.HasCutText());

        XmlSerializer attribute;
        attribute.WriteAttribute("name", cut);
        EXPECT_TRUE(attribute.HasCutText());

        XmlSerializer element;
        ASSERT_TRUE(element.BeginObject("doc"));
        element.Write("name", cut);
        element.EndObject();
        EXPECT_TRUE(element.HasCutText());
        EXPECT_FALSE(element.SaveToFile(file));

        XmlDeserializer deserializer;
        ASSERT_TRUE(deserializer.LoadFromFile(file));
        ASSERT_TRUE(deserializer.BeginObject("doc"));
        String name;
        EXPECT_TRUE(deserializer.ReadAttribute("name", name));
        EXPECT_EQ(name, "old");
    }
#pragma GCC diagnostic pop

    TEST(XmlFileTest, AFileThatCannotBeParsedIsRefused) {
        TestTempFolder folder("XmlFileTest");
        const Path file(folder.Write("broken.xml", "<root><unclosed></root>"));

        XmlDeserializer deserializer;
        EXPECT_FALSE(deserializer.LoadFromFile(file));
        EXPECT_TRUE(deserializer.HasErrors());
    }

}  // namespace BECore::Tests
