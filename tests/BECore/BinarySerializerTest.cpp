#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <Common/AllocCheck.h>
#include <Common/BinaryStreams.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/TempPath.h>
#include <Common/TestFiles.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr size_t kEmptyStreamSize = BinaryFormat::HeaderSize + 2 * sizeof(uint32_t) + BinaryFormat::PoolSectionHeadSize;
        /// Elements written before the allocation check and in it; the check is on the names, not on the growth of the buffer
        constexpr size_t kWarmUpElements = 64;
        constexpr size_t kCountedElements = 200;
        constexpr uint64_t kBufferGrowthBlocks = 16;

        /// One value of each type a serializer takes, a `const char*` among them
        template <typename Put>
        void PutEveryType(Put&& put) {
            put("bool", true);
            put("i8", int8_t{-8});
            put("u8", uint8_t{8});
            put("i16", int16_t{-16});
            put("u16", uint16_t{16});
            put("i32", int32_t{-32});
            put("u32", uint32_t{32});
            put("i64", int64_t{-64});
            put("u64", uint64_t{64});
            put("float", 1.5f);
            put("double", 2.5);
            put("string", StringView("text"));
            put("chars", "literal");
            put("pooled", "pool"_intern);
        }

        struct ParsedTable {
            BinaryFormat::StringTable table;
            Vector<String> texts;
            size_t end = 0;  ///< Where the table ends: the pool section starts here
        };

        /// The name table of @p bytes parsed with the format helpers, not with the reader (whose lookup is what the table is for)
        ParsedTable ParseTable(const Vector<uint8_t>& bytes) {
            ParsedTable parsed;
            EXPECT_TRUE(BinaryFormat::ParseStringTable(bytes.data(), BinaryFormat::HeaderSize, bytes.size(), parsed.table, parsed.end));
            for (uint32_t i = 0; i < parsed.table.count; ++i) {
                parsed.texts.push_back(String(parsed.table.Get(i)));
            }
            return parsed;
        }

        struct ParsedPool {
            BinaryFormat::PoolSection section;
            size_t end = 0;  ///< Where the section ends: the entries start here
            Vector<String> texts;
            Vector<uint64_t> hashes;
        };

        /// The pool section of @p bytes, parsed the same way
        ParsedPool ParsePool(const Vector<uint8_t>& bytes) {
            ParsedPool parsed;
            EXPECT_TRUE(BinaryFormat::ParsePoolSection(bytes.data(), ParseTable(bytes).end, bytes.size(), parsed.section, parsed.end));
            size_t at = parsed.section.entriesOffset;
            for (uint32_t i = 0; i < parsed.section.count; ++i) {
                const BinaryFormat::PoolEntryView entry = BinaryFormat::PoolEntryAt(bytes.data(), at);
                parsed.texts.emplace_back(entry.text);
                parsed.hashes.push_back(entry.hash);
                at = entry.next;
            }
            return parsed;
        }

        Vector<String> Texts(std::initializer_list<StringView> texts) {
            Vector<String> result;
            for (const StringView text : texts) {
                result.push_back(String(text));
            }
            return result;
        }

        /// An element with a number, a `PoolString` and a `String`
        void WriteElement(BinarySerializer& writer, int32_t id, const PoolString& color) {
            if (writer.BeginArrayElement()) {
                writer.WriteAttribute("id", id);
                writer.WriteAttribute("color", color);
                writer.WriteAttribute("label", StringView("inline label"));
                writer.EndArrayElement();
            }
        }

    }  // namespace

    TEST(BinarySerializerTest, BothTablesAreSortedAndHaveEachTextOnce) {
        BinarySerializer writer;
        size_t count = 3;
        if (writer.BeginArray("items", "item", count)) {
            WriteElement(writer, 1, "red"_intern);
            WriteElement(writer, 2, "blue"_intern);
            WriteElement(writer, 3, "red"_intern);
            writer.EndArray();
        }

        const Vector<uint8_t>& bytes = writer.GetData();
        EXPECT_EQ(ParseTable(bytes).texts, Texts({"color", "id", "items", "label"}));
        EXPECT_EQ(ParsePool(bytes).texts, Texts({"blue", "red"}));
    }

    TEST(BinarySerializerTest, ATextThatIsANameAndAPoolStringValueIsInBothTables) {
        BinarySerializer writer;
        writer.WriteAttribute("title", "title"_intern);
        writer.WriteAttribute("other", "title"_intern);

        const Vector<uint8_t>& bytes = writer.GetData();
        EXPECT_EQ(ParseTable(bytes).texts, Texts({"other", "title"}));
        EXPECT_EQ(ParsePool(bytes).texts, Texts({"title"}));
    }

    TEST(BinarySerializerTest, APoolStringValueIsInThePoolSectionAndAStringValueIsNot) {
        BinarySerializer writer;
        writer.WriteAttribute("s", StringView("inline_text_not_in_the_section"));
        writer.WriteAttribute("p", "pooled_text_in_the_section"_intern);
        writer.WriteAttribute("e", PoolString());

        const Vector<uint8_t>& bytes = writer.GetData();
        EXPECT_EQ(ParseTable(bytes).texts, Texts({"e", "p", "s"}));
        EXPECT_EQ(ParsePool(bytes).texts, Texts({"", "pooled_text_in_the_section"}));

        const Vector<BinaryStreams::Entry> tree = BinaryStreams::ReadTree(bytes);
        ASSERT_EQ(tree.size(), 3u);
        EXPECT_EQ(tree[0].tag, BinaryFormat::Tag::String);
        EXPECT_EQ(tree[0].text, "inline_text_not_in_the_section");
        EXPECT_EQ(tree[1].tag, BinaryFormat::Tag::PoolString);
        EXPECT_EQ(tree[1].text, "pooled_text_in_the_section");
        EXPECT_EQ(tree[2].tag, BinaryFormat::Tag::PoolString);
        EXPECT_EQ(tree[2].text, "");

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(bytes));
        PoolString emptied = "stale"_intern;
        EXPECT_TRUE(reader.ReadAttribute("e", emptied));
        EXPECT_TRUE(emptied.Empty());
    }

    TEST(BinarySerializerTest, TheSectionHoldsTheHashOfEachPoolStringAndTheChecksumOfItsBytes) {
        BinarySerializer writer;
        writer.WriteAttribute("a", "alpha"_intern);
        writer.WriteAttribute("b", "h\xC3\xA9llo"_intern);
        writer.WriteAttribute("c", "gamma"_intern);

        const Vector<uint8_t>& bytes = writer.GetData();
        const ParsedPool pool = ParsePool(bytes);
        ASSERT_EQ(pool.texts.size(), 3u);
        for (size_t i = 0; i < pool.texts.size(); ++i) {
            EXPECT_EQ(pool.hashes[i], PoolString::Intern(StringView(pool.texts[i])).HashValue()) << pool.texts[i].c_str();
            EXPECT_EQ(pool.hashes[i], StringUtils::GetHash(StringView(pool.texts[i]))) << pool.texts[i].c_str();
        }
        EXPECT_EQ(pool.section.hashFunction, Details::PoolHashFunctionId());
        EXPECT_EQ(pool.section.checksum, BinaryFormat::PoolSectionChecksum(bytes.data() + pool.section.entriesOffset, pool.section.bytes));
    }

    TEST(BinarySerializerTest, PoolSectionStatsAndForEachPoolTextDescribeTheSection) {
        BinarySerializer writer;
        EXPECT_EQ(writer.PoolSectionStats().count, 0u);
        EXPECT_EQ(writer.PoolSectionStats().bytes, 0u);

        writer.WriteAttribute("a", "alpha"_intern);
        writer.WriteAttribute("b", "alpha"_intern);
        writer.WriteAttribute("c", "beta_longer"_intern);
        writer.WriteAttribute("d", StringView("inline"));

        const ParsedPool pool = ParsePool(writer.GetData());
        EXPECT_EQ(writer.PoolSectionStats().count, pool.section.count);
        EXPECT_EQ(writer.PoolSectionStats().bytes, pool.section.bytes);

        Vector<String> visited;
        writer.ForEachPoolText([&visited](StringView text) { visited.push_back(String(text)); });
        eastl::sort(visited.begin(), visited.end());
        EXPECT_EQ(visited, Texts({"alpha", "beta_longer"}));
    }

    TEST(BinarySerializerTest, APoolStringOverTheLimitIsWrittenInlineAndKeptOutOfTheSection) {
        const String tooLong = FreshText("ser_long") + String(ReaderLimits::kMaxPoolStringBytes, 'x');
        ASSERT_GT(tooLong.size(), ReaderLimits::kMaxPoolStringBytes);
        BinarySerializer writer;
        writer.WriteAttribute("long", PoolString::Intern(StringView(tooLong)));
        writer.WriteAttribute("fine", "fits_in_the_pool"_intern);

        const Vector<uint8_t>& bytes = writer.GetData();
        EXPECT_EQ(ParsePool(bytes).texts, Texts({"fits_in_the_pool"}));
        const Vector<BinaryStreams::Entry> tree = BinaryStreams::ReadTree(bytes);
        ASSERT_EQ(tree.size(), 2u);
        EXPECT_EQ(tree[0].tag, BinaryFormat::Tag::String);
        EXPECT_EQ(tree[0].text, tooLong);

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(bytes));
        PoolString kept = "stale"_intern;
        EXPECT_FALSE(reader.ReadAttribute("long", kept));
        EXPECT_TRUE(reader.HasErrors());
        EXPECT_EQ(kept, "stale"_intern);
        String text;
        EXPECT_TRUE(reader.ReadAttribute("long", text));
        EXPECT_EQ(text, tooLong);
    }

// Pins the deprecated form until it is removed
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    TEST(BinarySerializerTest, TheDeprecatedWriteMakesTheSameEntriesAsWriteAttribute) {
        BinarySerializer written;
        PutEveryType([&written](StringView name, auto value) { written.Write(name, value); });

        BinarySerializer attributes;
        PutEveryType([&attributes](StringView name, auto value) { attributes.WriteAttribute(name, value); });

        EXPECT_EQ(written.GetData(), attributes.GetData());
    }
#pragma GCC diagnostic pop

    TEST(BinarySerializerTest, EntriesHoldTheSortedIndicesNotTheOrderOfFirstUse) {
        BinarySerializer writer;
        writer.WriteAttribute("z", "a"_intern);

        // clang-format off
        Vector<uint8_t> expected = {
            'B', 'E', 'B', 'N', 0x03, 0x00,                                                 // magic, version 3
            0x3E, 0x00, 0x00, 0x00,                                                         // payload size: 62
            0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,                                 // name table: 1 name, 1 byte of characters
            0x01, 0x00, 0x00, 0x00,                                                         // name end
            'z',                                                                            // 0 "z"
            0x01, 0x00, 0x00, 0x00,                                                         // pool section: 1 entry
            0x10, 0x00, 0x00, 0x00,                                                         //   16 bytes
            0x00, 0x00, 0x00, 0x00,                                                         //   hash function (stored below)
            0x00, 0x00, 0x00, 0x00,                                                         //   reserved
            0xB3, 0x41, 0xA2, 0xE0, 0xFE, 0x58, 0x75, 0x9D,                                 //   checksum
            0x8C, 0xEC, 0x01, 0x86, 0x4C, 0xDC, 0x63, 0xAF,                                 //   entry 0: the FNV-1a 64 hash of "a"
            0x01, 0x00, 0x00, 0x00, 'a', 0x00, 0x00, 0x00,                                  //   size 1, "a", NUL, padding
            0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                           // PoolString "z" = pool entry 0
        };
        // clang-format on
        // The id names the hash and the signedness of `char`, so it is the program's own
        BinaryFormat::Store<uint32_t>(expected.data() + BinaryFormat::HeaderSize + 13 + 2 * sizeof(uint32_t), Details::PoolHashFunctionId());
        EXPECT_EQ(writer.GetData(), expected);
    }

    TEST(BinarySerializerTest, TheSameShapeInAnotherFirstUseOrderGivesTheSameTables) {
        BinarySerializer forward;
        forward.WriteAttribute("a", "x"_intern);
        forward.WriteAttribute("b", "y"_intern);
        forward.WriteAttribute("c", "z"_intern);

        BinarySerializer backward;
        backward.WriteAttribute("c", "z"_intern);
        backward.WriteAttribute("b", "y"_intern);
        backward.WriteAttribute("a", "x"_intern);

        const Vector<uint8_t>& first = forward.GetData();
        const Vector<uint8_t>& second = backward.GetData();
        const size_t tablesBytes = ParsePool(first).end;
        ASSERT_EQ(tablesBytes, ParsePool(second).end);
        EXPECT_TRUE(eastl::equal(first.begin(), first.begin() + tablesBytes, second.begin()));
    }

    TEST(BinarySerializerTest, GetDataAfterMoreWritesHasTheNewEntries) {
        BinarySerializer writer;
        writer.WriteAttribute("first", int32_t{1});

        const Vector<uint8_t> before = writer.GetData();
        writer.WriteAttribute("second", "later"_intern);
        const Vector<uint8_t>& after = writer.GetData();
        EXPECT_NE(before, after);

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(after));
        int32_t first = 0;
        PoolString second;
        EXPECT_TRUE(reader.ReadAttribute("first", first));
        EXPECT_TRUE(reader.ReadAttribute("second", second));
        EXPECT_EQ(first, 1);
        EXPECT_EQ(second, "later"_intern);
    }

    TEST(BinarySerializerTest, GetDataWithoutAWriteInBetweenReturnsTheSameBytes) {
        BinarySerializer writer;
        writer.WriteAttribute("a", int32_t{1});

        const Vector<uint8_t>& first = writer.GetData();
        const Vector<uint8_t> copy = first;
        const Vector<uint8_t>& second = writer.GetData();
        EXPECT_EQ(second, copy);
        EXPECT_EQ(&first, &second);
    }

    TEST(BinarySerializerTest, ClosingAScopeAfterAGetDataIsInTheNextImage) {
        BinarySerializer writer;
        ASSERT_TRUE(writer.BeginObject("o"));
        writer.WriteAttribute("a", int32_t{1});
        const Vector<uint8_t> whileOpen = writer.GetData();
        writer.EndObject();

        // EndObject only patches the size of the scope: that alone makes the earlier image stale
        EXPECT_NE(writer.GetData(), whileOpen);
        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(writer.GetData()));
        int32_t value = 0;
        ASSERT_TRUE(reader.BeginObject("o"));
        EXPECT_TRUE(reader.ReadAttribute("a", value));
        EXPECT_EQ(value, 1);
    }

    TEST(BinarySerializerTest, ASerializerThatWroteNothingIsAnEmptyLoadableStream) {
        const BinarySerializer writer;
        EXPECT_EQ(writer.GetData().size(), kEmptyStreamSize);

        BinaryDeserializer reader;
        EXPECT_TRUE(reader.LoadFromBuffer(writer.GetData()));
        EXPECT_FALSE(reader.BeginObject("anything"));
        EXPECT_FALSE(reader.HasErrors());
    }

    TEST(BinarySerializerTest, ANameThatIsAlreadyInTheTableAllocatesNothingForTheName) {
        if constexpr (!AllocTracker::kEnabled) {
            GTEST_SKIP() << kNoAllocTracker;
        }

        BinarySerializer writer;
        size_t count = kWarmUpElements + kCountedElements;
        ASSERT_TRUE(writer.BeginArray("items", "item", count));
        const PoolString color = "red"_intern;
        for (size_t i = 0; i < kWarmUpElements; ++i) {
            WriteElement(writer, static_cast<int32_t>(i), color);
        }

        const AllocCount counted = CountAllocations([&] {
            for (size_t i = 0; i < kCountedElements; ++i) {
                WriteElement(writer, static_cast<int32_t>(i), color);
            }
        });
        writer.EndArray();

        // Four texts an element, 200 elements: a name that cost an allocation would show as hundreds
        EXPECT_LT(counted.count, kBufferGrowthBlocks);
    }

    namespace {

        constexpr StringView kEarlierBytes = "the save before";

        /// @p writer is within every limit: it saves, and the file loads
        void ExpectSavedAndLoadable(const BinarySerializer& writer) {
            const TestTempFolder folder("BinaryLimits");
            const Path file{folder.PathOf("data.bin")};

            EXPECT_EQ(writer.GetLimitError(), StringView());
            ASSERT_TRUE(writer.SaveToFile(file));
            BinaryDeserializer reader;
            EXPECT_TRUE(reader.LoadFromFile(file));
            EXPECT_FALSE(reader.HasErrors());
        }

        /// @p writer passed a limit: it says so, and a file that was there stays
        void ExpectRefused(const BinarySerializer& writer) {
            const TestTempFolder folder("BinaryLimits");
            const Path file{folder.Write("data.bin", String(kEarlierBytes))};

            EXPECT_NE(writer.GetLimitError(), StringView());
            EXPECT_FALSE(writer.SaveToFile(file));
            EXPECT_EQ(ReadFile(file), kEarlierBytes);
        }

        void WriteElements(BinarySerializer& writer, size_t elements) {
            size_t count = elements;
            ASSERT_TRUE(writer.BeginArray("items", "item", count));
            for (size_t i = 0; i < elements; ++i) {
                ASSERT_TRUE(writer.BeginArrayElement());
                writer.EndArrayElement();
            }
            writer.EndArray();
        }

        /// @p depth open objects and array elements at once; the innermost is an array element, so an array is on the way
        void WriteNested(BinarySerializer& writer, size_t depth) {
            for (size_t i = 1; i < depth; ++i) {
                ASSERT_TRUE(writer.BeginObject("o"));
            }
            WriteElements(writer, 0);
            size_t count = 1;
            ASSERT_TRUE(writer.BeginArray("last", "item", count));
            ASSERT_TRUE(writer.BeginArrayElement());
            writer.EndArrayElement();
            writer.EndArray();
            for (size_t i = 1; i < depth; ++i) {
                writer.EndObject();
            }
        }

    }  // namespace

    TEST(BinarySerializerTest, AnArrayIsSavedOnlyWithAsManyElementsAsAReaderTakes) {
        BinarySerializer atLimit;
        WriteElements(atLimit, ReaderLimits::kMaxArrayElements);
        ExpectSavedAndLoadable(atLimit);

        BinarySerializer past;
        WriteElements(past, ReaderLimits::kMaxArrayElements + 1);
        ExpectRefused(past);
    }

    TEST(BinarySerializerTest, NestingIsSavedOnlyAsDeepAsAReaderWalks) {
        BinarySerializer atLimit;
        WriteNested(atLimit, BinaryFormat::MaxDepth);
        ExpectSavedAndLoadable(atLimit);

        BinarySerializer past;
        WriteNested(past, BinaryFormat::MaxDepth + 1);
        ExpectRefused(past);
    }

    TEST(BinarySerializerTest, APoolStringIsSavedOnlyAsLongAsAReaderInterns) {
        const String longest(ReaderLimits::kMaxPoolStringBytes, 'a');
        BinarySerializer atLimit;
        atLimit.WriteAttribute("key", PoolString::Intern(longest));
        ExpectSavedAndLoadable(atLimit);

        BinarySerializer past;
        past.WriteAttribute("key", PoolString::Intern(longest + "a"));
        ExpectRefused(past);
    }

    TEST(BinarySerializerTest, AStreamLargerThanAReaderTakesIsNotSaved) {
        const String blob(ReaderLimits::kMaxBinaryStreamBytes, 'a');
        BinarySerializer past;
        past.WriteAttribute("blob", StringView(blob));
        ExpectRefused(past);
    }

}  // namespace BECore::Tests
