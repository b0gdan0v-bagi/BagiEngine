#include <BECore/Utils/ByteStream.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    TEST(ByteStreamTest, WritesLittleEndianAndReadsItBack) {
        Vector<uint8_t> bytes;
        bytes.push_back(uint8_t{0xEE});
        AppendU16(bytes, 0x0201);
        AppendU32(bytes, 0xF6050403u);
        EXPECT_EQ(bytes, (Vector<uint8_t>{0xEE, 0x01, 0x02, 0x03, 0x04, 0x05, 0xF6}));

        ByteCursor cursor(bytes);
        uint8_t byte = 0;
        uint16_t half = 0;
        uint32_t word = 0;
        ASSERT_TRUE(cursor.ReadU8(byte));
        ASSERT_TRUE(cursor.ReadU16(half));
        ASSERT_TRUE(cursor.ReadU32(word));
        EXPECT_EQ(byte, 0xEE);
        EXPECT_EQ(half, 0x0201);
        EXPECT_EQ(word, 0xF6050403u);
        EXPECT_EQ(cursor.Left(), 0u);
    }

    TEST(ByteStreamTest, AReadThatDoesNotFitMovesNothing) {
        const Vector<uint8_t> bytes{1, 2, 3};
        ByteCursor cursor(bytes);
        uint32_t word = 7;
        EXPECT_FALSE(cursor.ReadU32(word));
        EXPECT_EQ(word, 7u);
        EXPECT_FALSE(cursor.Peek(4));
        EXPECT_FALSE(cursor.Take(4));
        EXPECT_EQ(cursor.Left(), 3u);
        EXPECT_EQ(cursor.Position(), 0u);

        ASSERT_TRUE(cursor.Take(2));
        EXPECT_EQ(cursor.Position(), 2u);
        uint16_t half = 7;
        EXPECT_FALSE(cursor.ReadU16(half));
        EXPECT_EQ(half, 7);
        EXPECT_EQ(cursor.Left(), 1u);

        uint8_t byte = 0;
        ASSERT_TRUE(cursor.ReadU8(byte));
        EXPECT_EQ(byte, 3);
        EXPECT_FALSE(cursor.ReadU8(byte));
        EXPECT_EQ(byte, 3);
    }

    TEST(ByteStreamTest, ACountThatWouldWrapThePositionIsRefused) {
        const Vector<uint8_t> bytes{1, 2, 3};
        ByteCursor cursor(bytes);
        ASSERT_TRUE(cursor.Take(1));
        EXPECT_FALSE(cursor.Take(std::numeric_limits<size_t>::max()));
        EXPECT_FALSE(cursor.Peek(std::numeric_limits<size_t>::max()));
        EXPECT_EQ(cursor.Left(), 2u);
    }

    TEST(ByteStreamTest, PeekShowsWhatTakeThenReads) {
        const Vector<uint8_t> bytes{1, 2, 3};
        ByteCursor cursor(bytes);
        const Optional<Span<const uint8_t>> seen = cursor.Peek(2);
        ASSERT_TRUE(seen);
        EXPECT_EQ(cursor.Left(), 3u);

        const Optional<Span<const uint8_t>> taken = cursor.Take(2);
        ASSERT_TRUE(taken);
        EXPECT_EQ(taken->data(), seen->data());
        EXPECT_EQ(taken->size(), 2u);
        EXPECT_EQ(cursor.Left(), 1u);

        const Optional<Span<const uint8_t>> nothing = ByteCursor({}).Take(0);
        ASSERT_TRUE(nothing);
        EXPECT_TRUE(nothing->empty());
    }

}  // namespace BECore::Tests
