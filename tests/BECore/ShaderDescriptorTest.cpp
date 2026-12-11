#include <BECore/Renderer/Shader/ShaderDescriptor.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The first finding, or an empty text for a descriptor that was read
        String FirstFinding(const std::expected<ShaderDescriptor, Vector<String>>& read) {
            return read ? String() : (read.error().empty() ? String("<no finding>") : read.error().front());
        }

        constexpr StringView kGood = "<Shader source=\"Lit3D.slang\" vertexEntry=\"vsMain\" fragmentEntry=\"fsMain\">\n"
                                     "  <defines><item value=\"SHADOWED\"/><item value=\"LEVELS=4\"/></defines>\n"
                                     "  <webGlDefines><item value=\"BAGI_STORAGE_TEXTURE\"/></webGlDefines>\n"
                                     "</Shader>\n";

    }  // namespace

    TEST(ShaderDescriptorTest, ReadsAGoodFile) {
        const auto read = ReadShaderDescriptor(kGood);
        ASSERT_TRUE(read.has_value()) << FirstFinding(read).c_str();
        EXPECT_EQ(read->source, "Lit3D.slang");
        EXPECT_EQ(read->vertexEntry, "vsMain");
        EXPECT_EQ(read->fragmentEntry, "fsMain");
        EXPECT_TRUE(read->HasFragmentStage());
        ASSERT_EQ(read->defines.size(), 2u);
        EXPECT_EQ(read->defines[1], "LEVELS=4");
        ASSERT_EQ(read->webGlDefines.size(), 1u);
    }

    TEST(ShaderDescriptorTest, ADepthOnlyShaderHasNoFragmentEntry) {
        const auto read = ReadShaderDescriptor("<Shader source=\"ShadowDepth3D.slang\" vertexEntry=\"vsMain\"/>");
        ASSERT_TRUE(read.has_value()) << FirstFinding(read).c_str();
        EXPECT_FALSE(read->HasFragmentStage());
        EXPECT_TRUE(read->defines.empty());
    }

    TEST(ShaderDescriptorTest, EveryRefusalSaysWhatIsWrong) {
        struct Refusal {
            const char* text;
            const char* finding;
        };
        const Refusal refusals[] = {
            {"<Shader source=\"A.slang\" vertexEntry=\"vsMain\" fragmentEntri=\"fsMain\"/>", "fragmentEntri"},
            {"<Shader vertexEntry=\"vsMain\"/>", "source"},
            {"<Shader source=\"A.slang\"/>", "vertexEntry"},
            {"<Shader source=\"sub/A.slang\" vertexEntry=\"vsMain\"/>", "not a file name"},
            {"<Shader source=\"..\" vertexEntry=\"vsMain\"/>", "not a file name"},
            {"<Shader source=\"A.slang\" vertexEntry=\"vs Main\"/>", "not an entry point"},
            {"<Shader source=\"A.slang\" vertexEntry=\"vsMain\"><defines><item value=\"-DX\"/></defines></Shader>", "not NAME or NAME=value"},
            {"<Shader source=\"A.slang\" vertexEntry=\"vsMain\"><defines><item value=\"X=\"/></defines></Shader>", "not NAME or NAME=value"},
            {"<Shader source=\"A.slang\" vertexEntry=\"vsMain\"><webGlDefines><item value=\"X Y\"/></webGlDefines></Shader>", "webGlDefines[0]"},
            {"<Shader source=\"A.slang\" vertexEntry=\"vsMain\"><sources/></Shader>", "sources"},
            {"<Config source=\"A.slang\" vertexEntry=\"vsMain\"/>", "root element"},
            {"<Shader source=\"A.slang\" vertexEntry=\"vsMain\"", "not XML"},
        };
        for (const Refusal& refusal : refusals) {
            const auto read = ReadShaderDescriptor(StringView(refusal.text));
            ASSERT_FALSE(read.has_value()) << refusal.text;
            bool named = false;
            for (const String& finding : read.error()) {
                named = named || finding.find(refusal.finding) != String::npos;
            }
            EXPECT_TRUE(named) << refusal.text << " -> " << FirstFinding(read).c_str();
        }
    }

}  // namespace BECore::Tests
