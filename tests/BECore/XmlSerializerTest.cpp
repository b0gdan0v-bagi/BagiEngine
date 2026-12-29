#include <BECore/Reflection/XmlSerializer.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(XmlSerializerTest, AFailedSaveKeepsTheOldFile) {
        const TestTempFolder folder("XmlSerializer");
        const String old = "<root old=\"1\"/>";
        const Path file{folder.Write("data.xml", old)};
        // A folder where the temporary file goes makes the write fail
        MakeDirectory(Path{folder.PathOf("data.xml.tmp")});

        XmlSerializer writer;
        writer.WriteAttribute("value", int32_t{2});

        EXPECT_FALSE(writer.SaveToFile(file));
        EXPECT_EQ(ReadFile(file), old);
    }

}  // namespace BECore::Tests
