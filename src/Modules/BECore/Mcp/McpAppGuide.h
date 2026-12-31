#pragma once

#include <BECore/File/Path.h>
#include <BECore/Mcp/McpTable.h>
#include <BECore/Types/Types.h>
#include <expected>

namespace BECore {

    class FileSystem;

    /// Below a content root: what tools/control/export_app_guide.py writes
    inline constexpr StringView kMcpAppGuideFile = "assets/mcp/app.json";

    // The bounds of the file. The exporter and bagi_guide.py refuse the source that would break one: change both
    inline constexpr int64_t kMcpAppGuideFormat = 1;
    inline constexpr size_t kMaxMcpAppTopics = 16;
    inline constexpr size_t kMaxMcpAppSummaryBytes = 100;
    inline constexpr size_t kMaxMcpAppTopicBytes = 16 * 1024;
    inline constexpr size_t kMaxMcpAppGuideBytes = 128 * 1024;
    inline constexpr size_t kMinMcpAppRecipeKeywords = 3;
    inline constexpr size_t kMaxMcpAppRecipeKeywords = 8;
    inline constexpr size_t kMaxMcpAppRecipeBytes = 2000;

    /// What a program adds to the topics and recipes of the engine's table
    struct McpAppGuide {
        Vector<McpAppTopic> topics;
        Vector<McpRecipe> recipes;
    };

    /**
     * @brief The guide file of the program: that of the highest of its own content roots that has one, empty when none has
     *
     * An agent follows the text as instructions, so it is the program's own only: never of the engine's root (its guide is the table), of a root
     * with a project manifest (a package made from a project keeps the project in one), of a project folder or of a content overlay. The roots
     * are read directly, never through a mount point, where a layer above would answer.
     */
    [[nodiscard]] Path FindMcpAppGuide(const FileSystem& fileSystem);

    /// @p json is the text of the file, @p engine the table whose topics keep their names. All or nothing: the error says which part is wrong
    [[nodiscard]] std::expected<McpAppGuide, String> ParseMcpAppGuide(StringView json, const McpTable& engine);

    /// ParseMcpAppGuide() of the file at @p file, of which no more than kMaxMcpAppGuideBytes are read
    [[nodiscard]] std::expected<McpAppGuide, String> ReadMcpAppGuide(const Path& file, const McpTable& engine);

}  // namespace BECore
