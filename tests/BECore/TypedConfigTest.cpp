#include <BECore/Config/TypedConfig.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinaryFormat.h>
#include <Common/BinaryStreams.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace Streams = BinaryStreams;

    namespace {

        constexpr StringView kExpectedType = "Expected";

        String CookedRefusal(const Vector<Streams::Entry>& root) {
            Streams::Options options;
            options.version = BinaryFormat::TabledVersion;
            BinaryDeserializer reader;
            EXPECT_TRUE(reader.LoadFromBuffer(Streams::Build(root, options)));
            const auto checked = CheckCookedType(reader, kExpectedType);
            return checked.has_value() ? String() : checked.error();
        }

        Vector<Streams::Entry> StampedAs(StringView type) {
            return {Streams::Object(BinaryFormat::ContentStampName, {Streams::Text("root", type), Streams::Number("layout", uint64_t{0})})};
        }

    }  // namespace

    TEST(TypedConfig, ACookedDocumentIsTakenByTheTypeOfItsStamp) {
        EXPECT_EQ(CookedRefusal(StampedAs(kExpectedType)), "");
        EXPECT_EQ(CookedRefusal(StampedAs("Other")), "the cooked config holds a 'Other', not a 'Expected'");
        EXPECT_NE(CookedRefusal({}), "");
    }

    TEST(TypedConfig, ATypeNameOfADamagedFileBringsNoControlCharacterIntoTheLog) {
        EXPECT_EQ(CookedRefusal(StampedAs("Bad\nType\x7F")), "the cooked config holds a 'Bad?Type?', not a 'Expected'");
    }

    TEST(TypedConfig, AReadErrorNamesItsPathWhenItHasOne) {
        EXPECT_EQ(DescribeReadError({.path = "items[3].name", .errorMessage = "is missing"}), "items[3].name: is missing");
        EXPECT_EQ(DescribeReadError({.path = "", .errorMessage = "is missing"}), "is missing");
    }

}  // namespace BECore::Tests
