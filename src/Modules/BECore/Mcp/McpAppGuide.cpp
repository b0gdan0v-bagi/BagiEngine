#include "McpAppGuide.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Mcp/McpAppCard.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        /// How much of a key of the file an error quotes
        constexpr size_t kMaxQuotedBytes = 40;

        /// The values of the members @p keys of @p object, in their order; an error when one is missing or twice, or @p object has another
        template <size_t N>
        std::expected<Array<JsonView, N>, String> ReadExactMembers(JsonView object, const Array<StringView, N>& keys, StringView place) {
            if (!object.IsObject()) {
                return std::unexpected(Format("{} is no object", place));
            }
            Array<JsonView, N> values{};
            for (const JsonMember member : object.Members()) {
                size_t index = 0;
                while (index < N && !member.key.TextEquals(keys[index])) {
                    ++index;
                }
                if (index == N) {
                    String key;
                    member.key.ReadText(key);
                    return std::unexpected(Format("{} has the unknown key '{}'", place, Utf8::QuotableText(key, kMaxQuotedBytes)));
                }
                if (values[index].IsValid()) {
                    return std::unexpected(Format("{} has '{}' twice", place, keys[index]));
                }
                values[index] = member.value;
            }
            for (size_t index = 0; index < N; ++index) {
                if (!values[index].IsValid()) {
                    return std::unexpected(Format("{} has no '{}'", place, keys[index]));
                }
            }
            return values;
        }

        bool ReadBoundedText(JsonView value, size_t maxBytes, String& out) {
            return value.ReadText(out) && !out.empty() && out.size() <= maxBytes;
        }

        std::unexpected<String> WrongText(StringView place, StringView key, size_t maxBytes) {
            return std::unexpected(Format("{}.{} is no string of 1 to {} bytes", place, key, maxBytes));
        }

        bool IsTopicName(StringView name) {
            const auto isLetter = [](char letter) { return letter >= 'a' && letter <= 'z'; };
            return !name.empty() && isLetter(name.front()) && std::all_of(name.begin(), name.end(), [&](char letter) { return isLetter(letter) || AsciiText::IsDigit(letter) || letter == '_'; });
        }

        /// As the exporter makes one of a heading
        bool IsRecipeName(StringView name) {
            return !name.empty() && name.front() != '-' &&
                   std::all_of(name.begin(), name.end(), [](char letter) { return (letter >= 'a' && letter <= 'z') || AsciiText::IsDigit(letter) || letter == '_' || letter == '-'; });
        }

        const McpAppTopic* FindAppTopic(const McpAppGuide& guide, StringView name) {
            for (const McpAppTopic& topic : guide.topics) {
                if (StringView(topic.topic) == name) {
                    return &topic;
                }
            }
            return nullptr;
        }

        std::expected<McpAppTopic, String> ReadTopic(JsonView item, StringView place, const McpTable& engine, const McpAppGuide& guide) {
            const auto members = ReadExactMembers(item, Array<StringView, 3>{"topic", "summary", "text"}, place);
            if (!members) {
                return std::unexpected(members.error());
            }
            const auto& [name, summary, text] = *members;
            McpAppTopic topic;
            if (!name.ReadText(topic.topic) || !IsTopicName(topic.topic)) {
                return std::unexpected(Format("{}.topic is no name of [a-z][a-z0-9_]*", place));
            }
            if (StringView(topic.topic) == kMcpAppTopic || engine.FindTopic(topic.topic) != nullptr) {
                return std::unexpected(Format("{}: the editor's own server has a topic '{}' already", place, Utf8::QuotableText(topic.topic, kMaxQuotedBytes)));
            }
            if (FindAppTopic(guide, topic.topic) != nullptr) {
                return std::unexpected(Format("{}: the topic '{}' is there twice", place, Utf8::QuotableText(topic.topic, kMaxQuotedBytes)));
            }
            if (!ReadBoundedText(summary, kMaxMcpAppSummaryBytes, topic.summary)) {
                return WrongText(place, "summary", kMaxMcpAppSummaryBytes);
            }
            if (!ReadBoundedText(text, kMaxMcpAppTopicBytes, topic.text)) {
                return WrongText(place, "text", kMaxMcpAppTopicBytes);
            }
            return topic;
        }

        std::expected<McpRecipe, String> ReadRecipe(JsonView item, StringView place, const McpAppGuide& guide) {
            const auto members = ReadExactMembers(item, Array<StringView, 5>{"topic", "recipe", "title", "keywords", "text"}, place);
            if (!members) {
                return std::unexpected(members.error());
            }
            const auto& [topic, name, title, keywords, text] = *members;
            McpRecipe recipe;
            if (!topic.ReadText(recipe.topic) || FindAppTopic(guide, recipe.topic) == nullptr) {
                return std::unexpected(Format("{}.topic is no topic of the file", place));
            }
            if (!name.ReadText(recipe.recipe) || !IsRecipeName(recipe.recipe)) {
                return std::unexpected(Format("{}.recipe is no name of [a-z0-9_-]", place));
            }
            for (const McpRecipe& other : guide.recipes) {
                if (other.topic == recipe.topic && other.recipe == recipe.recipe) {
                    return std::unexpected(Format("{}: the recipe is there twice", place));
                }
            }
            if (!title.ReadText(recipe.title) || recipe.title.empty()) {
                return std::unexpected(Format("{}.title is no string with a text", place));
            }
            if (!keywords.IsArray() || keywords.Size() < kMinMcpAppRecipeKeywords || keywords.Size() > kMaxMcpAppRecipeKeywords) {
                return std::unexpected(Format("{}.keywords is no list of {} to {}", place, kMinMcpAppRecipeKeywords, kMaxMcpAppRecipeKeywords));
            }
            for (const JsonView keyword : keywords.Items()) {
                if (!keyword.ReadText(recipe.keywords.emplace_back()) || recipe.keywords.back().empty()) {
                    return std::unexpected(Format("{}.keywords holds what is no string with a text", place));
                }
            }
            if (!ReadBoundedText(text, kMaxMcpAppRecipeBytes, recipe.text)) {
                return WrongText(place, "text", kMaxMcpAppRecipeBytes);
            }
            return recipe;
        }

    }  // namespace

    Path FindMcpAppGuide(const FileSystem& fileSystem) {
        const Vector<Path> roots = fileSystem.GetProgramRoots();
        for (auto root = roots.rbegin(); root != roots.rend(); ++root) {
            // The engine's root is the one added first
            if (*root == fileSystem.GetContentRoots().front() || IsRegularFile(*root / kProjectManifestFile)) {
                continue;
            }
            Path file = *root / kMcpAppGuideFile;
            if (IsRegularFile(file)) {
                return file;
            }
        }
        return {};
    }

    std::expected<McpAppGuide, String> ParseMcpAppGuide(StringView json, const McpTable& engine) {
        JsonTape tape;
        if (const auto parsed = tape.Parse(json); !parsed) {
            return std::unexpected(Format("no JSON: {} at offset {}", parsed.error().message, parsed.error().offset));
        }
        const auto members = ReadExactMembers(JsonView(tape, 0), Array<StringView, 3>{"format", "topics", "recipes"}, "the file");
        if (!members) {
            return std::unexpected(members.error());
        }
        const auto& [format, topics, recipes] = *members;
        if (format.AsInt64() != kMcpAppGuideFormat) {
            return std::unexpected(Format("'format' is not {}", kMcpAppGuideFormat));
        }
        if (!topics.IsArray() || topics.Size() == 0 || topics.Size() > kMaxMcpAppTopics) {
            return std::unexpected(Format("'topics' is no list of 1 to {}", kMaxMcpAppTopics));
        }
        if (!recipes.IsArray()) {
            return std::unexpected(String("'recipes' is no list"));
        }

        McpAppGuide guide;
        for (const JsonView item : topics.Items()) {
            auto topic = ReadTopic(item, Format("topics[{}]", guide.topics.size()), engine, guide);
            if (!topic) {
                return std::unexpected(std::move(topic.error()));
            }
            guide.topics.push_back(std::move(*topic));
        }
        for (const JsonView item : recipes.Items()) {
            auto recipe = ReadRecipe(item, Format("recipes[{}]", guide.recipes.size()), guide);
            if (!recipe) {
                return std::unexpected(std::move(recipe.error()));
            }
            guide.recipes.push_back(std::move(*recipe));
        }
        for (const McpAppTopic& topic : guide.topics) {
            if (std::none_of(guide.recipes.begin(), guide.recipes.end(), [&topic](const McpRecipe& recipe) { return recipe.topic == topic.topic; })) {
                return std::unexpected(Format("the topic '{}' has no recipe", Utf8::QuotableText(topic.topic, kMaxQuotedBytes)));
            }
        }
        return guide;
    }

    std::expected<McpAppGuide, String> ReadMcpAppGuide(const Path& file, const McpTable& engine) {
        const auto text = ReadTextFile(file.View(), kMaxMcpAppGuideBytes);
        if (!text) {
            return std::unexpected(text.error());
        }
        return ParseMcpAppGuide(*text, engine);
    }

}  // namespace BECore
