// ReplaceAtPath: the splice of a JSON value into the text of a snapshot, which a put of a screen reads back strictly.

#include <BECore/Widgets/ContentSnapshot.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kWhole = R"({"elements":[{"name":"A","children":[]},{"name":"B"}],"variants":[]})";

        /// The text with the value at @p path replaced, or `code` of the refusal
        String Replaced(StringView path, StringView raw) {
            const std::expected<PropertyPath, PathError> parsed = ParsePropertyPath(path);
            EXPECT_TRUE(parsed.has_value()) << String(path).c_str();
            if (!parsed) {
                return {};
            }
            const std::expected<String, ControlError> text = ReplaceAtPath(kWhole, *parsed, raw);
            return text ? *text : String(text.error().code);
        }

    }  // namespace

    TEST(ContentSnapshotTest, AMemberAnElementAndAWholeListAreReplacedAndTheRestOfTheTextStays) {
        EXPECT_EQ(Replaced("elements[1].name", R"("C")"), R"({"elements":[{"name":"A","children":[]},{"name":"C"}],"variants":[]})");
        EXPECT_EQ(Replaced("elements[0]", R"({"name":"Z"})"), R"({"elements":[{"name":"Z"},{"name":"B"}],"variants":[]})");
        EXPECT_EQ(Replaced("elements[0].children", R"([{"name":"K"}])"), R"({"elements":[{"name":"A","children":[{"name":"K"}]},{"name":"B"}],"variants":[]})");
        EXPECT_EQ(Replaced("variants", "[1, 2]"), R"({"elements":[{"name":"A","children":[]},{"name":"B"}],"variants":[1, 2]})");
    }

    TEST(ContentSnapshotTest, AMemberTheObjectLeavesOutIsAddedToIt) {
        EXPECT_EQ(Replaced("elements[1].color", R"("@x")"), R"({"elements":[{"name":"A","children":[]},{"name":"B","color":"@x"}],"variants":[]})");
        EXPECT_EQ(Replaced("elements[0].children[0]", "{}"), "out_of_range");
    }

    TEST(ContentSnapshotTest, AnEmptyPathIsTheValueItself) {
        const std::expected<String, ControlError> text = ReplaceAtPath(kWhole, PropertyPath{}, R"({"elements":[]})");

        ASSERT_TRUE(text.has_value());
        EXPECT_EQ(*text, R"({"elements":[]})");
    }

    TEST(ContentSnapshotTest, APathTheTextDoesNotHaveOrTheValueCannotTakeIsRefusedWithItsCode) {
        EXPECT_EQ(Replaced("elements[2]", "{}"), "out_of_range");
        EXPECT_EQ(Replaced("nothing.deeper", "{}"), "not_found");
        EXPECT_EQ(Replaced("elements.name", "1"), "invalid_path");
        EXPECT_EQ(Replaced("elements[1].name[0]", "1"), "invalid_path");
        EXPECT_EQ(Replaced("elements[0].children[0].x", "1"), "out_of_range");
        EXPECT_EQ(Replaced("elements[0].name", "{not json"), "invalid_params");
    }

}  // namespace BECore::Tests
