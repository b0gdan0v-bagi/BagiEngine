#include <BECore/Renderer/Shader/ShaderBinary.h>
#include <BECore/ShaderTestSupport.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TempPath.h>

namespace BECore::Tests {

    namespace {

        Vector<uint8_t> Bytes(StringView text) {
            return Vector<uint8_t>(text.begin(), text.end());
        }

        /// A shader made in code: two forms of both stages, a frame block, three vertex inputs, a texture and a parameter
        CompiledShader MakeTinyShader() {
            CompiledShader shader;
            shader.name = "Tiny";
            shader.reflection.frameConstantsSize = 64;
            shader.reflection.drawConstantsSize = 80;
            shader.reflection.textureSlots = 1;
            shader.reflection.fragmentStage = true;
            shader.reflection.vertexLocations = {0, 1, 2};
            shader.reflection.textureNames = {"baseColor"};
            shader.reflection.parameters = {{.name = "tint", .offset = 64, .components = 4, .defaultValue = {0.5f, 0.25f, 1.0f, 1.0f}, .color = true}};
            shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Vertex, {1, 2, 3, 4});
            shader.blobs.Set(ShaderForm::VulkanSpirv, ShaderStage::Fragment, {5, 6});
            shader.blobs.Set(ShaderForm::Metal, ShaderStage::Vertex, Bytes("vs"));
            shader.blobs.Set(ShaderForm::Metal, ShaderStage::Fragment, Bytes("fs"));
            return shader;
        }

        // Where the fields of MakeTinyShader sit in its bytes (the layout of ShaderBinary.h, a four byte name, three locations, a texture, a parameter)
        constexpr size_t kVersionAt = 4;
        constexpr size_t kNameLengthAt = 8;
        constexpr size_t kNameAt = 12;
        constexpr size_t kDrawSizeAt = 20;
        constexpr size_t kTextureSlotsAt = 24;
        constexpr size_t kFragmentFlagAt = 32;
        constexpr size_t kScreenFlagAt = 33;
        constexpr size_t kLocationCountAt = 34;
        constexpr size_t kTextureCountAt = 50;
        constexpr size_t kTextureNameLengthAt = 54;
        constexpr size_t kParameterCountAt = 67;
        constexpr size_t kParameterNameAt = 75;
        constexpr size_t kParameterOffsetAt = 79;
        constexpr size_t kComponentsAt = 83;
        constexpr size_t kDefaultAt = 84;
        constexpr size_t kColorAt = 100;
        constexpr size_t kBlobCountAt = 101;
        constexpr size_t kTableAt = 105;
        constexpr size_t kEntryBytes = 10;

        size_t EntryAt(size_t index) {
            return kTableAt + index * kEntryBytes;
        }

        void SetU32(Vector<uint8_t>& bytes, size_t at, uint32_t value) {
            for (size_t i = 0; i < sizeof(uint32_t); ++i) {
                bytes[at + i] = static_cast<uint8_t>(value >> (8 * i));
            }
        }

        String RefusalOf(const Vector<uint8_t>& bytes) {
            const auto read = ReadShaderBinary({bytes.data(), bytes.size()});
            return read ? String() : read.error();
        }

        void ExpectRefused(const Vector<uint8_t>& bytes, const char* phrase) {
            const String refusal = RefusalOf(bytes);
            EXPECT_NE(refusal.find(phrase), String::npos) << "wanted '" << phrase << "', got '" << refusal.c_str() << "'";
        }

        std::expected<CompiledShader, String> Read(const Vector<uint8_t>& bytes) {
            return ReadShaderBinary({bytes.data(), bytes.size()});
        }

        Vector<uint8_t> TinyBytes() {
            return WriteShaderBinary(MakeTinyShader());
        }

    }  // namespace

    TEST(ShaderBinaryTest, AShaderReadsBackEqualAndWritesTheSameBytes) {
        const CompiledShader tiny = MakeTinyShader();
        const Vector<uint8_t> bytes = WriteShaderBinary(tiny);
        EXPECT_EQ(WriteShaderBinary(tiny), bytes);
        const auto read = Read(bytes);
        EXPECT_EQ(Require(read), tiny);
        EXPECT_EQ(WriteShaderBinary(*read), bytes);
    }

    TEST(ShaderBinaryTest, ACookOfFewerFormsLeavesTheOthersMissing) {
        CompiledShader shader = MakeTinyShader();
        shader.blobs = {};
        shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Vertex, Bytes("v"));
        shader.blobs.Set(ShaderForm::GlslEs, ShaderStage::Fragment, Bytes("f"));
        const auto read = Read(WriteShaderBinary(shader));
        const CompiledShader& back = Require(read);
        EXPECT_TRUE(back.blobs.Has(ShaderForm::GlslEs, ShaderStage::Fragment));
        EXPECT_EQ(back.blobs.Find(ShaderForm::VulkanSpirv, ShaderStage::Vertex), nullptr);
        EXPECT_EQ(back.blobs.Find(ShaderForm::Metal, ShaderStage::Fragment), nullptr);
    }

    TEST(ShaderBinaryTest, TheScreenTextureMarkSurvivesTheFile) {
        CompiledShader shader = MakeTinyShader();
        shader.reflection.screenTexture = true;
        const auto read = Read(WriteShaderBinary(shader));
        EXPECT_EQ(Require(read), shader);
    }

    TEST(ShaderBinaryTest, ADepthOnlyShaderHasNoFragmentBlob) {
        CompiledShader shader = MakeTinyShader();
        shader.reflection.fragmentStage = false;
        shader.reflection.textureSlots = 0;
        shader.reflection.textureNames.clear();
        shader.blobs = {};
        shader.blobs.Set(ShaderForm::Metal, ShaderStage::Vertex, Bytes("vs"));
        const auto read = Read(WriteShaderBinary(shader));
        EXPECT_EQ(Require(read), shader);
    }

    TEST(ShaderBinaryTest, ACompiledShaderOfTheEngineReadsBackEqual) {
        BAGI_SKIP_WITHOUT_SHADER_TOOLS();
        const TestTempFolder work("ShaderBinaryTest");
        struct Row {
            const char* name;
            ShaderDescriptor descriptor;
        };
        const Row rows[] = {
            {"Draw2D", ShippedDescriptor("Draw2D")},
            {"Lit3DSkinned", ShippedDescriptor("Lit3DSkinned")},
        };
        for (const Row& row : rows) {
            const auto compiled = CompileShader(row.name, MakeEngineShaderRequest(row.descriptor, work.PathOf(".")));
            const CompiledShader& shader = Require(compiled);
            const Vector<uint8_t> bytes = WriteShaderBinary(shader);
            const auto read = Read(bytes);
            EXPECT_EQ(Require(read), shader) << row.name;
            EXPECT_EQ(WriteShaderBinary(*read), bytes) << row.name;
        }
    }

    TEST(ShaderBinaryTest, EveryCutOfAFileIsRefused) {
        const Vector<uint8_t> bytes = TinyBytes();
        for (size_t length = 0; length < bytes.size(); ++length) {
            EXPECT_FALSE(ReadShaderBinary({bytes.data(), length}).has_value()) << length;
        }
    }

    TEST(ShaderBinaryTest, AnotherMagicIsRefused) {
        Vector<uint8_t> bytes = TinyBytes();
        bytes[0] = 'X';
        ExpectRefused(bytes, "not a shader binary");
    }

    TEST(ShaderBinaryTest, AVersionMismatchSaysWhichSideIsOlder) {
        Vector<uint8_t> bytes = TinyBytes();
        SetU32(bytes, kVersionAt, kShaderBinaryVersion + 1);
        ExpectRefused(bytes, "newer");
        SetU32(bytes, kVersionAt, kShaderBinaryVersion - 1);
        ExpectRefused(bytes, "older");
    }

    TEST(ShaderBinaryTest, ABadNameIsRefused) {
        Vector<uint8_t> empty = TinyBytes();
        SetU32(empty, kNameLengthAt, 0);
        ExpectRefused(empty, "name");
        Vector<uint8_t> huge = TinyBytes();
        SetU32(huge, kNameLengthAt, 0xFFFFFFFFu);
        ExpectRefused(huge, "name");
        Vector<uint8_t> control = TinyBytes();
        control[kNameAt] = '\n';
        ExpectRefused(control, "control character");
    }

    TEST(ShaderBinaryTest, AnInconsistentInterfaceIsRefused) {
        Vector<uint8_t> textures = TinyBytes();
        SetU32(textures, kTextureSlotsAt, kMaxShaderTextureSlots + 1);
        ExpectRefused(textures, "texture slots");
        Vector<uint8_t> flag = TinyBytes();
        flag[kFragmentFlagAt] = 2;
        ExpectRefused(flag, "fragment stage flag");
        Vector<uint8_t> screen = TinyBytes();
        screen[kScreenFlagAt] = 2;
        ExpectRefused(screen, "screen texture flag");
        // The last slot is a screen texture's alone
        Vector<uint8_t> numbered = TinyBytes();
        SetU32(numbered, kTextureSlotsAt, kMaxNumberedTextureSlots + 1);
        ExpectRefused(numbered, "numbered texture slots");
        Vector<uint8_t> noSlot = TinyBytes();
        noSlot[kScreenFlagAt] = 1;
        SetU32(noSlot, kTextureSlotsAt, 0);
        ExpectRefused(noSlot, "screen texture and no texture slot");
        Vector<uint8_t> locations = TinyBytes();
        SetU32(locations, kLocationCountAt, kMaxShaderVertexLocations + 1);
        ExpectRefused(locations, "vertex locations");
        // A count the bytes cannot hold is refused before anything is sized by it
        Vector<uint8_t> unreachable = TinyBytes();
        SetU32(unreachable, kLocationCountAt, kMaxShaderVertexLocations);
        ExpectRefused(unreachable, "vertex locations");
    }

    TEST(ShaderBinaryTest, HostileTextureNamesAndParametersAreRefused) {
        const auto refusedU32 = [](size_t at, uint32_t value, const char* phrase) {
            Vector<uint8_t> bytes = TinyBytes();
            SetU32(bytes, at, value);
            ExpectRefused(bytes, phrase);
        };
        const auto refusedByte = [](size_t at, uint8_t value, const char* phrase) {
            Vector<uint8_t> bytes = TinyBytes();
            bytes[at] = value;
            ExpectRefused(bytes, phrase);
        };
        refusedU32(kDrawSizeAt, kMaxDrawConstantsBytes + kConstantsAlignment, "draw block is larger");
        refusedU32(kTextureCountAt, 0, "texture names");
        refusedU32(kTextureNameLengthAt, 0, "empty or too long");
        refusedU32(kTextureNameLengthAt, 0xFFFFFFFFu, "empty or too long");
        refusedU32(kParameterCountAt, static_cast<uint32_t>(kMaxShaderParameters) + 1, "more parameters");
        refusedByte(kParameterNameAt, '\n', "control character");
        refusedU32(kParameterOffsetAt, 68, "outside the draw block");
        refusedU32(kParameterOffsetAt, 0xFFFFFFFCu, "outside the draw block");
        refusedU32(kDefaultAt, 0x7FC00000u, "not finite");
        refusedByte(kComponentsAt, 0, "no component or more than four");
        refusedByte(kComponentsAt, 5, "no component or more than four");
        refusedByte(kColorAt, 2, "colour mark");
    }

    TEST(ShaderBinaryTest, ABlobCountOutsideTheLimitsIsRefused) {
        Vector<uint8_t> none = TinyBytes();
        SetU32(none, kBlobCountAt, 0);
        ExpectRefused(none, "blob count");
        Vector<uint8_t> many = TinyBytes();
        SetU32(many, kBlobCountAt, static_cast<uint32_t>(kMaxShaderBlobs + 1));
        ExpectRefused(many, "blob count");
        Vector<uint8_t> beyond = TinyBytes();
        SetU32(beyond, kBlobCountAt, static_cast<uint32_t>(kMaxShaderBlobs));
        ExpectRefused(beyond, "blob table");
    }

    TEST(ShaderBinaryTest, ABadTableEntryIsRefused) {
        Vector<uint8_t> form = TinyBytes();
        form[EntryAt(1)] = static_cast<uint8_t>(kShaderFormCount);
        ExpectRefused(form, "does not know");
        Vector<uint8_t> stage = TinyBytes();
        stage[EntryAt(1) + 1] = static_cast<uint8_t>(kShaderStageCount);
        ExpectRefused(stage, "does not know");

        Vector<uint8_t> twice = TinyBytes();
        twice[EntryAt(1) + 1] = static_cast<uint8_t>(ShaderStage::Vertex);
        ExpectRefused(twice, "twice");
        Vector<uint8_t> unordered = TinyBytes();
        unordered[EntryAt(0) + 1] = static_cast<uint8_t>(ShaderStage::Fragment);
        unordered[EntryAt(1) + 1] = static_cast<uint8_t>(ShaderStage::Vertex);
        ExpectRefused(unordered, "order");
    }

    TEST(ShaderBinaryTest, ABlobThatDoesNotFitItsPlaceIsRefused) {
        Vector<uint8_t> overlapping = TinyBytes();
        SetU32(overlapping, EntryAt(1) + 2, 0);
        ExpectRefused(overlapping, "overlaps");
        Vector<uint8_t> gap = TinyBytes();
        SetU32(gap, EntryAt(1) + 2, 5);
        ExpectRefused(gap, "overlaps another or leaves a gap");
        Vector<uint8_t> outside = TinyBytes();
        SetU32(outside, EntryAt(3) + 6, 100);
        ExpectRefused(outside, "past the end");
        Vector<uint8_t> wrapping = TinyBytes();
        SetU32(wrapping, EntryAt(3) + 2, 0xFFFFFFFFu);
        ExpectRefused(wrapping, "past the end");
        Vector<uint8_t> empty = TinyBytes();
        SetU32(empty, EntryAt(0) + 6, 0);
        ExpectRefused(empty, "empty");
        Vector<uint8_t> huge = TinyBytes();
        SetU32(huge, EntryAt(0) + 6, static_cast<uint32_t>(kMaxShaderBlobBytes + 1));
        ExpectRefused(huge, "over the limit");
    }

    TEST(ShaderBinaryTest, BytesAfterTheLastBlobAreRefused) {
        Vector<uint8_t> bytes = TinyBytes();
        bytes.push_back(0);
        ExpectRefused(bytes, "after its last blob");
    }

    TEST(ShaderBinaryTest, ABlobSetThatContradictsTheReflectionIsRefused) {
        Vector<uint8_t> noFragment = TinyBytes();
        noFragment[kFragmentFlagAt] = 0;
        ExpectRefused(noFragment, "fragment blob does not agree");

        CompiledShader missing = MakeTinyShader();
        missing.blobs = {};
        missing.blobs.Set(ShaderForm::Metal, ShaderStage::Vertex, Bytes("vs"));
        ExpectRefused(WriteShaderBinary(missing), "does not agree");

        CompiledShader headless = MakeTinyShader();
        headless.blobs = {};
        headless.blobs.Set(ShaderForm::Metal, ShaderStage::Fragment, Bytes("fs"));
        ExpectRefused(WriteShaderBinary(headless), "no vertex blob");
    }

    TEST(ShaderBinaryTest, AFileOverTheSizeLimitIsRefused) {
        const Vector<uint8_t> bytes(kMaxShaderBinaryBytes + 1);
        const String refusal = RefusalOf(bytes);
        EXPECT_NE(refusal.find("larger"), String::npos) << refusal.c_str();
    }

}  // namespace BECore::Tests
