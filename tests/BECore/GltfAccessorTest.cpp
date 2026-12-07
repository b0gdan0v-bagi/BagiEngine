#include <BECore/Control/JsonTape.h>
#include <BECore/Model/GlbContainer.h>
#include <BECore/Model/GltfAccessor.h>
#include <Common/GlbBuilder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        /// A built file with its document parsed: what an accessor is opened over
        struct Document {
            explicit Document(Vector<uint8_t> bytes) : file(std::move(bytes)) {
                const GlbChunks chunks = Require(SplitGlb({file.data(), file.size()}));
                EXPECT_TRUE(tape.Parse(chunks.json).has_value()) << String(chunks.json).c_str();
                buffers = GltfBuffers::Create(JsonView(tape, 0), chunks.binary);
            }

            Vector<uint8_t> file;
            JsonTape tape;
            std::expected<GltfBuffers, String> buffers = std::unexpected(String("not read"));
        };

        std::expected<GltfAccessor, String> Open(const Document& document, uint32_t index = 0) {
            if (!document.buffers) {
                return std::unexpected(document.buffers.error());
            }
            return document.buffers->Open(index);
        }

        /// The refusal of accessor 0 of a document with one bufferView of 16 bytes, empty when it opens
        String RefusalOf(StringView accessor) {
            GlbBuilder builder;
            const float values[4] = {};
            builder.View(values, sizeof(values));
            builder.RawAccessor(accessor);
            const Document document(builder.Build());
            const std::expected<GltfAccessor, String> opened = Open(document);
            return opened ? String{} : opened.error();
        }

        std::expected<GlbChunks, String> Split(const Vector<uint8_t>& file) {
            return SplitGlb({file.data(), file.size()});
        }

        Vector<uint8_t> WithLength(Vector<uint8_t> file) {
            const uint32_t length = static_cast<uint32_t>(file.size());
            std::memcpy(file.data() + 2 * sizeof(uint32_t), &length, sizeof(length));
            return file;
        }

    }  // namespace

    TEST(GltfAccessorTest, ContainerGivesTheChunksAndSkipsUnknownOnes) {
        Vector<uint8_t> file = MakeGlbHeader(0);
        AppendGlbChunk(file, kGlbJsonChunkType, "{}", 2, ' ');
        AppendGlbChunk(file, 0x12345678, "xxxx", 4, 0);
        const uint8_t binary[4] = {1, 2, 3, 4};
        AppendGlbChunk(file, kGlbBinaryChunkType, binary, sizeof(binary), 0);
        file = WithLength(std::move(file));

        const GlbChunks chunks = Require(Split(file));
        EXPECT_EQ(chunks.json, "{}  ");
        ASSERT_EQ(chunks.binary.size(), 4u);
        EXPECT_EQ(chunks.binary[3], 4);
    }

    TEST(GltfAccessorTest, ContainerRefusesABrokenFile) {
        const Vector<uint8_t> good = MakeGlb("{}", {});
        ASSERT_TRUE(Split(good).has_value());

        const auto refused = [](const Vector<uint8_t>& file, StringView why) {
            const auto chunks = Split(file);
            ASSERT_FALSE(chunks.has_value()) << String(why).c_str();
            EXPECT_TRUE(Contains(chunks.error(), why)) << chunks.error().c_str();
        };

        Vector<uint8_t> file = good;
        file.resize(11);
        refused(file, "shorter than a glb header");

        refused(MakeGlbHeader(12, 0x12345678), "not a glb file");
        refused(MakeGlbHeader(12, kGlbMagicWord, 1), "version 1");
        refused(MakeGlbHeader(13), "13 bytes");
        refused(MakeGlbHeader(4), "4 bytes");
        refused(MakeGlbHeader(12), "no JSON chunk");

        // The chunk says more than the file has
        file = good;
        file[12] = 0xF0;
        refused(file, "past the end");

        file = good;
        file.resize(file.size() + 4, 0);
        refused(WithLength(file), "cut off");

        file = MakeGlbHeader(0);
        AppendGlbChunk(file, kGlbBinaryChunkType, "abcd", 4, 0);
        refused(WithLength(file), "not JSON");

        file = good;
        AppendGlbChunk(file, kGlbBinaryChunkType, "abcd", 4, 0);
        AppendGlbChunk(file, kGlbBinaryChunkType, "abcd", 4, 0);
        refused(WithLength(file), "second BIN");

        file = good;
        AppendGlbChunk(file, kGlbJsonChunkType, "{}", 2, ' ');
        refused(WithLength(file), "second JSON");
    }

    TEST(GltfAccessorTest, StridedReadSkipsTheBytesBetweenElements) {
        GlbBuilder builder;
        // Two VEC2 of floats, each followed by one float that belongs to something else
        const float values[6] = {1.0f, 2.0f, -1.0f, 3.0f, 4.0f, -1.0f};
        builder.View(values, sizeof(values), 12);
        builder.RawAccessor(R"({"bufferView":0,"componentType":5126,"count":2,"type":"VEC2"})");
        const Document document(builder.Build());

        const GltfAccessor accessor = Require(Open(document));
        Vector<float> read;
        ASSERT_TRUE(accessor.ReadFloats(read).has_value());
        EXPECT_EQ(read, (Vector<float>{1.0f, 2.0f, 3.0f, 4.0f}));
    }

    TEST(GltfAccessorTest, NormalizedIntegersBecomeFractions) {
        GlbBuilder builder;
        builder.Accessor<uint8_t>("SCALAR", {0, 51, 255}, true);
        builder.Accessor<int16_t>("SCALAR", {-32768, -32767, 32767}, true);
        builder.Accessor<uint16_t>("SCALAR", {65535, 7});
        const Document document(builder.Build());

        Vector<float> read;
        ASSERT_TRUE(Require(Open(document, 0)).ReadFloats(read).has_value());
        EXPECT_EQ(read, (Vector<float>{0.0f, 0.2f, 1.0f}));
        ASSERT_TRUE(Require(Open(document, 1)).ReadFloats(read).has_value());
        EXPECT_EQ(read, (Vector<float>{-1.0f, -1.0f, 1.0f}));
        Vector<uint32_t> indices;
        ASSERT_TRUE(Require(Open(document, 2)).ReadUints(indices).has_value());
        EXPECT_EQ(indices, (Vector<uint32_t>{65535, 7}));
        EXPECT_FALSE(Require(Open(document, 1)).ReadUints(indices).has_value());
    }

    TEST(GltfAccessorTest, ANonFiniteFloatIsRefused) {
        GlbBuilder builder;
        builder.Accessor<float>("SCALAR", {1.0f, std::numeric_limits<float>::quiet_NaN()});
        const Document document(builder.Build());

        Vector<float> read;
        const auto result = Require(Open(document)).ReadFloats(read);
        ASSERT_FALSE(result.has_value());
        EXPECT_TRUE(Contains(result.error(), "not finite")) << result.error().c_str();
    }

    TEST(GltfAccessorTest, ARangeOutsideItsViewIsRefused) {
        EXPECT_EQ(RefusalOf(R"({"bufferView":0,"componentType":5126,"count":4,"type":"SCALAR"})"), "");

        const StringView outside[] = {
            R"({"bufferView":0,"componentType":5126,"count":5,"type":"SCALAR"})",
            R"({"bufferView":0,"componentType":5126,"count":4,"byteOffset":4,"type":"SCALAR"})",
            R"({"bufferView":0,"componentType":5126,"count":1,"byteOffset":4294967295,"type":"SCALAR"})",
            R"({"bufferView":0,"componentType":5126,"count":4294967295,"type":"MAT4"})",
            // 2^30 elements of 4 bytes are 0 in 32 bits
            R"({"bufferView":0,"componentType":5126,"count":1073741825,"type":"SCALAR"})",
        };
        for (const StringView accessor : outside) {
            EXPECT_TRUE(Contains(RefusalOf(accessor), "do not fit")) << String(accessor).c_str();
        }
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":0,"componentType":5126,"count":18446744073709551617,"type":"SCALAR"})"), "'count'"));
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":1,"componentType":5126,"count":1,"type":"SCALAR"})"), "bufferView 1 of 1"));
    }

    TEST(GltfAccessorTest, UnsupportedAccessorsAreRefused) {
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":0,"componentType":5126,"count":1,"type":"SCALAR","sparse":{}})"), "sparse"));
        EXPECT_TRUE(Contains(RefusalOf(R"({"componentType":5126,"count":1,"type":"SCALAR"})"), "without a bufferView"));
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":0,"componentType":5124,"count":1,"type":"SCALAR"})"), "componentType"));
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":0,"componentType":5126,"count":1,"type":"MAT3"})"), "type"));
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":0,"componentType":5126,"count":0,"type":"SCALAR"})"), "no elements"));
        EXPECT_TRUE(Contains(RefusalOf(R"({"bufferView":0,"componentType":5126,"count":1,"type":"SCALAR","normalized":true})"), "normalized"));
    }

    TEST(GltfAccessorTest, ViewsAndBuffersOutsideTheBinaryChunkAreRefused) {
        const uint8_t binary[8] = {};
        const auto refusal = [&binary](StringView json) {
            const Document document(MakeGlb(json, {binary, sizeof(binary)}));
            const std::expected<GltfAccessor, String> opened = Open(document);
            return opened ? String{} : opened.error();
        };
        const auto withView = [&refusal](StringView view) {
            return refusal(Format(R"({{"buffers":[{{"byteLength":8}}],"bufferViews":[{}],"accessors":[{{"bufferView":0,"componentType":5121,"count":1,"type":"SCALAR"}}]}})", view));
        };

        EXPECT_EQ(withView(R"({"buffer":0,"byteLength":8})"), "");
        EXPECT_TRUE(Contains(withView(R"({"buffer":0,"byteOffset":4,"byteLength":5})"), "past the 8 bytes"));
        EXPECT_TRUE(Contains(withView(R"({"buffer":0,"byteOffset":4294967295,"byteLength":4294967295})"), "past the 8 bytes"));
        EXPECT_TRUE(Contains(withView(R"({"buffer":1,"byteLength":8})"), "'buffer'"));
        EXPECT_TRUE(Contains(withView(R"({"buffer":0,"byteLength":8,"byteStride":2000})"), "byteStride"));

        EXPECT_TRUE(Contains(refusal(R"({"buffers":[{"byteLength":9}]})"), "within the 8 bytes"));
        EXPECT_TRUE(Contains(refusal(R"({"buffers":[{"byteLength":8,"uri":"data.bin"}]})"), "uri"));
        EXPECT_TRUE(Contains(refusal(R"({"buffers":[{"byteLength":8},{"byteLength":8}]})"), "more than one buffer"));
    }

}  // namespace BECore::Tests
