#include <BECore/Utils/ByteIO.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    TEST(ByteIO, WordsAreWrittenTheLowByteFirst) {
        Vector<uint8_t> out;
        PutU16(out, 0x0201);
        PutU32(out, 0x06050403);
        EXPECT_EQ(out, (Vector<uint8_t>{1, 2, 3, 4, 5, 6}));
        EXPECT_EQ(LoadU16({out.data(), out.size()}, 0), 0x0201);
        EXPECT_EQ(LoadU32({out.data(), out.size()}, 2), 0x06050403u);
    }

    TEST(ByteIO, AReadThatDoesNotFitMovesNothing) {
        const Array<uint8_t, 3> bytes{7, 8, 9};
        ByteCursor cursor({bytes.data(), bytes.size()});
        uint32_t word = 0;
        EXPECT_FALSE(cursor.ReadU32(word));
        EXPECT_FALSE(cursor.Take(bytes.size() + 1).has_value());
        EXPECT_FALSE(cursor.Peek(bytes.size() + 1).has_value());
        EXPECT_EQ(cursor.Position(), 0u);
        uint8_t first = 0;
        ASSERT_TRUE(cursor.ReadU8(first));
        EXPECT_EQ(first, 7);
    }

    TEST(ByteIO, TakeGivesNothingToNothingAndAllThatIsLeft) {
        const Array<uint8_t, 3> bytes{7, 8, 9};
        ByteCursor cursor({bytes.data(), bytes.size()});
        const auto none = cursor.Take(0);
        ASSERT_TRUE(none.has_value());
        EXPECT_TRUE(none->empty());
        EXPECT_EQ(cursor.Left(), bytes.size());
        const auto all = cursor.Take(bytes.size());
        ASSERT_TRUE(all.has_value());
        EXPECT_EQ(all->size(), bytes.size());
        EXPECT_EQ(cursor.Left(), 0u);
        uint8_t value = 0;
        EXPECT_FALSE(cursor.ReadU8(value));
    }

}  // namespace BECore::Tests
