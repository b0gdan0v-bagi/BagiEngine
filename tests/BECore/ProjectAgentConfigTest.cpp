#include <BECore/Control/ControlSettings.h>
#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/FileSystem/ProjectAgentConfig.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr StringView kTokenVariable = "BAGI_MCP_TOKEN";
        constexpr StringView kUrlVariable = "BAGI_MCP_URL";
        constexpr size_t kTokenLikeRun = 16;

        bool IsTokenCharacter(char symbol) {
            return (symbol >= '0' && symbol <= '9') || (symbol >= 'a' && symbol <= 'z') || (symbol >= 'A' && symbol <= 'Z') || symbol == '_' || symbol == '-';
        }

        /// Without the long names that are no secret: the two variables and a tool the note names
        String WithoutKnownNames(StringView text) {
            String rest(text);
            for (const StringView variable : {kTokenVariable, kUrlVariable, StringView("project_note_write")}) {
                for (size_t at = rest.find(variable.data(), 0, variable.size()); at != String::npos; at = rest.find(variable.data(), at, variable.size())) {
                    rest.erase(at, variable.size());
                }
            }
            return rest;
        }

        bool IsJsonFile(const ProjectAgentFile& file) {
            return file.path.ends_with(".json");
        }

        size_t LongestTokenRun(StringView text) {
            size_t longest = 0;
            size_t run = 0;
            for (const char symbol : text) {
                run = IsTokenCharacter(symbol) ? run + 1 : 0;
                longest = std::max(longest, run);
            }
            return longest;
        }

    }  // namespace

    TEST(ProjectAgentConfigTest, EveryTextIsAnObjectWithTheEditorsServer) {
        for (const ProjectAgentFile& file : kProjectAgentFiles) {
            if (!IsJsonFile(file)) {
                continue;
            }
            JsonTape tape;
            ASSERT_TRUE(tape.Parse(file.text).has_value()) << String(file.path).c_str();
            const JsonView root(tape, 0);
            ASSERT_TRUE(root.IsObject()) << String(file.path).c_str();
            EXPECT_NE(file.text.find(Format("\"{}\"", kProjectAgentServerName)), StringView::npos) << String(file.path).c_str();
            EXPECT_EQ(file.text.back(), '\n') << String(file.path).c_str();
        }
    }

    TEST(ProjectAgentConfigTest, TheFilesHoldTheVariableAndNoSecret) {
        for (const ProjectAgentFile& file : kProjectAgentFiles) {
            if (!IsJsonFile(file)) {
                continue;
            }
            EXPECT_NE(file.text.find(kTokenVariable), StringView::npos) << String(file.path).c_str();
            EXPECT_LT(LongestTokenRun(WithoutKnownNames(file.text)), kTokenLikeRun) << String(file.path).c_str();
        }
    }

    TEST(ProjectAgentConfigTest, TheAgentsNoteNamesTheServerAndTheGuideAndHoldsNoSecret) {
        EXPECT_NE(kProjectAgentsMd.find(kProjectAgentServerName), StringView::npos);
        EXPECT_NE(kProjectAgentsMd.find("guide("), StringView::npos);
        EXPECT_NE(kProjectAgentsMd.find("project_notes"), StringView::npos);
        EXPECT_NE(kProjectAgentsMd.find("project_note_write"), StringView::npos);
        EXPECT_EQ(kProjectAgentsMd.back(), '\n');
        EXPECT_LT(LongestTokenRun(WithoutKnownNames(kProjectAgentsMd)), kTokenLikeRun);
    }

    TEST(ProjectAgentConfigTest, ClaudesNoteImportsTheAgentsNoteAndGeminiReadsIt) {
        EXPECT_EQ(kProjectClaudeMd, "@AGENTS.md\n");
        EXPECT_NE(kGeminiSettingsJson.find("\"fileName\": [\"AGENTS.md\""), StringView::npos);
    }

    TEST(ProjectAgentConfigTest, TheDefaultAddressIsTheEditorsMcpPort) {
        const String ending = Format(":{}/mcp}}\"", kDefaultMcpPort);
        EXPECT_NE(kClaudeMcpJson.find(ending), StringView::npos) << ending.c_str();
    }

}  // namespace BECore::Tests
