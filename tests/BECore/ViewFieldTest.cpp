#include <Common/Printers.h>
#include <Widgets/PanelAssets/ViewField.h>
#include <Widgets/PanelAssets/ViewText.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        template <typename T>
        concept WrittenByValue = requires(T & field, const T& value) {
            SetIfChanged<T>(field, value);
        };

    }  // namespace

    // A String taken by value would be copied on every frame that changes nothing
    static_assert(!WrittenByValue<String>);
    static_assert(WrittenByValue<uint32_t>);

    TEST(ViewFieldTest, ATextIsWrittenOnlyWhenItDiffers) {
        String field = "old";
        EXPECT_FALSE(SetIfChanged(field, "old"));
        EXPECT_TRUE(SetIfChanged(field, "new"));
        EXPECT_EQ(field, "new");
        const String same = "new";
        EXPECT_FALSE(SetIfChanged(field, same));
        EXPECT_TRUE(SetIfChanged(field, StringView()));
        EXPECT_TRUE(field.empty());
    }

    TEST(ViewFieldTest, APlainValueIsWrittenOnlyWhenItDiffers) {
        uint32_t field = 1;
        EXPECT_FALSE(SetIfChanged(field, 1u));
        EXPECT_TRUE(SetIfChanged(field, 2u));
        EXPECT_EQ(field, 2u);
    }

    TEST(ViewFieldTest, ATimestampIsShownToTheMinute) {
        EXPECT_EQ(MinuteOfTimestamp("2026-01-31T10:15:42Z"), "2026-01-31 10:15");
        EXPECT_EQ(MinuteOfTimestamp("2026-01-31"), "2026-01-31");
        EXPECT_EQ(MinuteOfTimestamp("soon"), "soon");
    }

}  // namespace BECore::Tests
