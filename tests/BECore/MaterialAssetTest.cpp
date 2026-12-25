#include <BECore/Renderer/Material/MaterialAsset.h>
#include <BECore/Renderer/Material/MaterialPacking.h>
#include <BECore/Renderer/Render3D/Renderer3DConstants.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <algorithm>
#include <cstring>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kGood = R"(<Material shader="Water" cull="None" blend="Add" depthWrite="false">
  <parameters>
    <item name="tint" x="0.5" y="0.25" z="1"/>
    <item name="scale" x="2" y="3" z="4"/>
  </parameters>
  <textures>
    <item name="detail" texturePath="assets/foam.png"/>
    <item name="ghost" spriteId="Ghost"/>
  </textures>
</Material>)";

        MaterialAsset Read(StringView text) {
            const auto read = ReadMaterialAsset(text);
            EXPECT_TRUE(read.has_value()) << (read ? "" : read.error().front().c_str());
            return read ? *read : MaterialAsset{};
        }

        /// A block of a colour, a two component value behind it and a float with a default; two textures
        ShaderReflection MakeShader() {
            ShaderReflection shader;
            shader.drawConstantsSize = 32;
            shader.parameters = {{.name = "tint", .offset = 0, .components = 4, .color = true},
                                 {.name = "scale", .offset = 16, .components = 2},
                                 {.name = "gloss", .offset = 24, .components = 1, .defaultValue = {0.75f}}};
            shader.textureNames = {"baseColor", "detail"};
            shader.textureSlots = 2;
            return shader;
        }

        float FloatAt(const PackedMaterial& packed, uint32_t offset) {
            float value = 0.0f;
            std::memcpy(&value, packed.constants.data() + offset, sizeof(value));
            return value;
        }

    }  // namespace

    TEST(MaterialAssetTest, ReadsTheShaderStateAndValues) {
        const MaterialAsset asset = Read(kGood);
        EXPECT_EQ(asset.shader, "Water"_intern);
        EXPECT_EQ(asset.cull, CullMode::None);
        EXPECT_EQ(asset.blend, BlendMode::Add);
        EXPECT_TRUE(asset.depthTest);
        EXPECT_FALSE(asset.depthWrite);
        ASSERT_EQ(asset.parameters.size(), 2u);
        EXPECT_EQ(asset.parameters[0].y, 0.25f);
        // The alpha nobody wrote leaves a colour opaque
        EXPECT_EQ(asset.parameters[0].w, 1.0f);
        ASSERT_EQ(asset.textures.size(), 2u);
        EXPECT_EQ(asset.textures[0].texturePath, "assets/foam.png"_intern);
    }

    TEST(MaterialAssetTest, ATextureSaysTheWrapModeOfEachAxisAndClampsWhereItSaysNone) {
        const MaterialAsset asset = Read(R"(<Material><textures>
  <item name="road" texturePath="road.png" wrapU="Mirror" wrapV="Repeat"/>
  <item name="sign" texturePath="sign.png"/>
</textures></Material>)");
        ASSERT_EQ(asset.textures.size(), 2u);
        EXPECT_EQ(asset.textures[0].wrapU, TextureWrap::Mirror);
        EXPECT_EQ(asset.textures[0].wrapV, TextureWrap::Repeat);
        EXPECT_EQ(asset.textures[1].wrapU, TextureWrap::Clamp);
        EXPECT_EQ(asset.textures[1].wrapV, TextureWrap::Clamp);
    }

    TEST(MaterialAssetTest, EveryRefusalSaysWhatIsWrongAndWhere) {
        struct Refusal {
            const char* text;
            const char* finding;
        };
        const Refusal refusals[] = {
            {"<Material>\n<parameters><item name=\"a\" q=\"1\"/></parameters>\n</Material>", "q"},
            {"<Material>\n<parameters><item name=\"a\" x=\"much\"/></parameters>\n</Material>", "much"},
            {"<Material>\n<parameters><item name=\"a\"/><item name=\"a\"/></parameters>\n</Material>", "'a' is listed twice"},
            {"<Material>\n<parameters><item x=\"1\"/></parameters>\n</Material>", "has no name"},
            {"<Material>\n<textures><item name=\"a\"/></textures>\n</Material>", "neither texturePath nor spriteId"},
            {"<Material>\n<textures><item name=\"a\" texturePath=\"a.png\" wrapU=\"Tile\"/></textures>\n</Material>", "Tile"},
            {"<Material>\n<parameters mystery=\"1\"/>\n</Material>", "mystery"},
        };
        for (const Refusal& refusal : refusals) {
            const auto read = ReadMaterialAsset(StringView(refusal.text));
            ASSERT_FALSE(read.has_value()) << refusal.text;
            bool named = false;
            for (const String& finding : read.error()) {
                named = named || (finding.find(refusal.finding) != String::npos && finding.find("(line 2)") != String::npos);
            }
            EXPECT_TRUE(named) << refusal.text << " -> " << read.error().front().c_str();
        }
        EXPECT_FALSE(ReadMaterialAsset("<Material cull=\"Sideways\"/>").has_value());
        EXPECT_FALSE(ReadMaterialAsset("<Shader/>").has_value());
        EXPECT_FALSE(ReadMaterialAsset("<Material").has_value());
    }

    TEST(MaterialAssetTest, ValuesArePackedAtTheOffsetsOfTheShader) {
        const PackedMaterial packed = PackMaterial(Read(kGood), MakeShader());
        EXPECT_EQ(packed.constantsSize, 32u);
        // The colour is written as sRGB and packed linear, its alpha as it is
        EXPECT_FLOAT_EQ(FloatAt(packed, 0), SrgbUnitToLinear(0.5f));
        EXPECT_FLOAT_EQ(FloatAt(packed, 4), SrgbUnitToLinear(0.25f));
        EXPECT_FLOAT_EQ(FloatAt(packed, 8), 1.0f);
        EXPECT_FLOAT_EQ(FloatAt(packed, 12), 1.0f);
        // A value of two components leaves the third of the file out of the block
        EXPECT_EQ(FloatAt(packed, 16), 2.0f);
        EXPECT_EQ(FloatAt(packed, 20), 3.0f);
        // Unset: the default of the shader
        EXPECT_EQ(FloatAt(packed, 24), 0.75f);
        EXPECT_EQ(FloatAt(packed, 28), 0.0f);
    }

    TEST(MaterialAssetTest, TexturesGoToTheSlotOfTheirNameAndUnknownNamesAreFindings) {
        MaterialAsset asset = Read(kGood);
        asset.parameters.push_back({});
        asset.parameters.back().name = "shine"_intern;
        const PackedMaterial packed = PackMaterial(asset, MakeShader());
        EXPECT_TRUE(packed.textures[0].name.Empty());
        EXPECT_EQ(packed.textures[1].texturePath, "assets/foam.png"_intern);
        EXPECT_EQ(packed.findings, (Vector<String>{"the shader has no parameter 'shine'", "the shader has no texture 'ghost'"}));
        EXPECT_EQ(asset.parameters.size(), 3u);
    }

    TEST(MaterialAssetTest, TheLitSurfaceTakesItsOwnNames) {
        const PackedMaterial unset = PackMaterial(MaterialAsset{}, LitSurfaceReflection());
        const ShaderReflection& lit = LitSurfaceReflection();
        // White, a normal map at full lean and no cutout
        EXPECT_EQ(FloatAt(unset, lit.parameters[0].offset), 1.0f);
        EXPECT_EQ(FloatAt(unset, lit.parameters[1].offset), 1.0f);
        EXPECT_EQ(FloatAt(unset, lit.parameters[2].offset), 0.0f);

        const PackedMaterial packed = PackMaterial(Read(R"(<Material>
  <parameters><item name="tint" x="1"/><item name="normalScale" x="0.5"/><item name="alphaCutoff" x="0.25"/><item name="occlusionStrength" x="0.5"/></parameters>
  <textures><item name="baseColor" texturePath="a.png"/><item name="normalMap" texturePath="n.png"/><item name="metallicRoughnessMap" texturePath="m.png"/>
    <item name="occlusionMap" texturePath="o.png"/><item name="emissiveMap" texturePath="e.png"/></textures>
</Material>)"),
                                                   lit);
        EXPECT_TRUE(packed.findings.empty());
        EXPECT_EQ(packed.textures[1].texturePath, "n.png"_intern);
        EXPECT_EQ(packed.textures[2].texturePath, "m.png"_intern);
        EXPECT_EQ(packed.textures[3].texturePath, "o.png"_intern);
        EXPECT_EQ(packed.textures[4].texturePath, "e.png"_intern);
        const auto strength = std::ranges::find(lit.parameters, "occlusionStrength", [](const ShaderParameter& parameter) { return StringView(parameter.name); });
        ASSERT_NE(strength, lit.parameters.end());
        EXPECT_EQ(FloatAt(packed, strength->offset), 0.5f);
        EXPECT_EQ(FloatAt(unset, strength->offset), 1.0f);
    }

}  // namespace BECore::Tests
