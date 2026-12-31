#include "McpTable.h"

#include <BECore/Control/JsonTape.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Mcp/McpAppCard.h>
#include <BECore/Mcp/McpAppGuide.h>
#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        /// Below the `assets` of the engine
        constexpr StringView kTableFile = "mcp/editor.json";

        namespace Keys {
            constexpr StringView kServer = "server";
            constexpr StringView kInstructions = "instructions";
            constexpr StringView kTools = "tools";
            constexpr StringView kName = "name";
            constexpr StringView kDescription = "description";
            constexpr StringView kInputSchema = "inputSchema";
            constexpr StringView kProperties = "properties";
            constexpr StringView kRequired = "required";
            constexpr StringView kRun = "run";
            constexpr StringView kRenames = "renames";
            constexpr StringView kDefaults = "defaults";
            constexpr StringView kWrites = "writes";
            constexpr StringView kEndsGroup = "endsGroup";
            constexpr StringView kNext = "next";
            constexpr StringView kNextWhen = "nextWhen";
            constexpr StringView kGuide = "guide";
            constexpr StringView kScriptGuide = "scriptGuide";
            constexpr StringView kHints = "hints";
            constexpr StringView kRecipes = "recipes";
            constexpr StringView kTopic = "topic";
            constexpr StringView kRecipe = "recipe";
            constexpr StringView kTitle = "title";
            constexpr StringView kKeywords = "keywords";
            constexpr StringView kText = "text";
            constexpr StringView kPrompts = "prompts";
            constexpr StringView kArgument = "argument";
            constexpr StringView kIntro = "intro";
            constexpr StringView kReads = "reads";
        }  // namespace Keys

        namespace RunNames {
            constexpr StringView kCall = "call";
            constexpr StringView kGuide = "guide";
            constexpr StringView kHowto = "howto";
            constexpr StringView kImage = "image";
            constexpr StringView kScriptGuide = "scriptGuide";
        }  // namespace RunNames

        bool ReadMember(JsonView object, StringView key, String& out) {
            const Optional<JsonView> member = object.Find(key);
            return member && member->ReadText(out);
        }

        bool ReadMember(JsonView object, StringView key, bool& out) {
            const Optional<JsonView> member = object.Find(key);
            const Optional<bool> value = member ? member->AsBool() : std::nullopt;
            out = value.value_or(false);
            return value.has_value();
        }

        /// An optional text: absent is empty, a member of another type is wrong
        bool ReadOptionalText(JsonView object, StringView key, String& out) {
            const Optional<JsonView> member = object.Find(key);
            return !member || member->ReadText(out);
        }

        bool ReadStrings(JsonView array, Vector<String>& out) {
            if (!array.IsArray()) {
                return false;
            }
            for (const JsonView item : array.Items()) {
                if (!item.ReadText(out.emplace_back())) {
                    return false;
                }
            }
            return true;
        }

        Optional<McpToolRun> ParseRun(StringView name) {
            if (name == RunNames::kCall) {
                return McpToolRun::Call;
            }
            if (name == RunNames::kGuide) {
                return McpToolRun::Guide;
            }
            if (name == RunNames::kHowto) {
                return McpToolRun::Howto;
            }
            if (name == RunNames::kImage) {
                return McpToolRun::Image;
            }
            if (name == RunNames::kScriptGuide) {
                return McpToolRun::ScriptGuide;
            }
            return std::nullopt;
        }

        bool ReadRecipe(JsonView item, McpRecipe& recipe) {
            const Optional<JsonView> keywords = item.Find(Keys::kKeywords);
            return ReadMember(item, Keys::kTopic, recipe.topic) && ReadMember(item, Keys::kRecipe, recipe.recipe) && ReadMember(item, Keys::kTitle, recipe.title) && keywords &&
                   ReadStrings(*keywords, recipe.keywords) && ReadMember(item, Keys::kText, recipe.text);
        }

        bool ReadPrompt(const McpTable& table, JsonView item, McpPrompt& prompt) {
            const Optional<JsonView> argument = item.Find(Keys::kArgument);
            const Optional<JsonView> reads = item.Find(Keys::kReads);
            if (!ReadMember(item, Keys::kName, prompt.name) || !ReadMember(item, Keys::kTitle, prompt.title) || !ReadMember(item, Keys::kDescription, prompt.description) ||
                !ReadMember(item, Keys::kIntro, prompt.intro) || !argument || !argument->IsObject() || !ReadMember(*argument, Keys::kName, prompt.argument) ||
                !ReadMember(*argument, Keys::kDescription, prompt.argumentDescription) || !reads || !reads->IsArray() || reads->Size() == 0) {
                return false;
            }
            for (const JsonView read : reads->Items()) {
                McpPromptRead& entry = prompt.reads.emplace_back();
                if (!ReadMember(read, Keys::kTopic, entry.topic) || !ReadMember(read, Keys::kRecipe, entry.recipe) || table.FindRecipe(entry.topic, entry.recipe) == nullptr) {
                    return false;
                }
            }
            return true;
        }

        /// Reads one item of `tools` into @p tool and appends what `tools/list` says of it to @p list
        bool ReadTool(JsonView item, McpTool& tool, JsonWriter& list) {
            String run;
            String description;
            const Optional<JsonView> schema = item.Find(Keys::kInputSchema);
            const Optional<JsonView> renames = item.Find(Keys::kRenames);
            if (!ReadMember(item, Keys::kName, tool.name) || !ReadMember(item, Keys::kDescription, description) || !ReadMember(item, Keys::kRun, run) || !schema || !schema->IsObject() || !renames ||
                !renames->IsObject() || !ReadMember(item, Keys::kWrites, tool.writes) || !ReadMember(item, Keys::kEndsGroup, tool.endsGroup)) {
                return false;
            }
            const Optional<McpToolRun> parsedRun = ParseRun(run);
            if (!parsedRun) {
                return false;
            }
            tool.run = *parsedRun;
            if (!ReadOptionalText(item, Keys::kNext, tool.next) || !ReadOptionalText(item, Keys::kNextWhen, tool.nextWhen) || (tool.next.empty() && !tool.nextWhen.empty())) {
                return false;
            }
            for (const JsonMember member : renames->Members()) {
                McpRename& rename = tool.renames.emplace_back();
                if (!member.key.ReadText(rename.argument) || !member.value.ReadText(rename.param)) {
                    return false;
                }
            }
            if (const Optional<JsonView> defaults = item.Find(Keys::kDefaults)) {
                if (!defaults->IsObject()) {
                    return false;
                }
                for (const JsonMember member : defaults->Members()) {
                    McpDefault& entry = tool.defaults.emplace_back();
                    if (!member.key.ReadText(entry.param) || !member.value.ReadText(entry.text)) {
                        return false;
                    }
                }
            }
            // No `properties` member: the tool takes no argument
            if (const Optional<JsonView> properties = schema->Find(Keys::kProperties)) {
                if (!properties->IsObject()) {
                    return false;
                }
                for (const JsonMember member : properties->Members()) {
                    if (!member.key.ReadText(tool.arguments.emplace_back())) {
                        return false;
                    }
                }
            }
            const Optional<JsonView> required = schema->Find(Keys::kRequired);
            if (required && !ReadStrings(*required, tool.required)) {
                return false;
            }

            list.BeginObject();
            list.Member(Keys::kDescription, StringView(description));
            list.Key(Keys::kInputSchema);
            WriteJson(list, *schema);
            list.Member(Keys::kName, StringView(tool.name));
            list.EndObject();
            return true;
        }

        /// Puts the line that names the program after the first line of @p instructions
        void AddProgramLine(String& instructions, StringView name) {
            const String line = name.empty() ? String("guide(\"app\") says what program this editor runs.\n") : Format("This editor runs \"{}\"; guide(\"app\") says what it is.\n", name);
            size_t firstEnd = instructions.find('\n');
            if (firstEnd == String::npos) {
                firstEnd = instructions.size();
                instructions.push_back('\n');
            }
            instructions.insert(firstEnd + 1, line);
        }

        /// The `result` of `prompts/list`
        void WritePromptsList(const Vector<McpPrompt>& prompts, String& out) {
            JsonWriter list(out);
            list.BeginObject();
            list.Key("prompts");
            list.BeginArray();
            for (const McpPrompt& prompt : prompts) {
                list.BeginObject();
                list.Key("arguments");
                list.BeginArray();
                list.BeginObject();
                list.Member(Keys::kDescription, StringView(prompt.argumentDescription));
                list.Member(Keys::kName, StringView(prompt.argument));
                list.Member(Keys::kRequired, false);
                list.EndObject();
                list.EndArray();
                list.Member(Keys::kDescription, StringView(prompt.description));
                list.Member(Keys::kName, StringView(prompt.name));
                list.Member(Keys::kTitle, StringView(prompt.title));
                list.EndObject();
            }
            list.EndArray();
            list.EndObject();
        }

    }  // namespace

    std::expected<IntrusivePtr<McpTable>, String> McpTable::Parse(StringView json) {
        const auto wrong = [](StringView part) { return std::unexpected(Format("the MCP table is wrong at '{}'", part)); };

        JsonTape tape;
        if (const auto parsed = tape.Parse(json); !parsed) {
            return std::unexpected(Format("the MCP table is no JSON: {} at offset {}", parsed.error().message, parsed.error().offset));
        }
        const JsonView root(tape, 0);
        IntrusivePtr<McpTable> table = New<McpTable>(PassKey<McpTable>{});

        if (!ReadMember(root, Keys::kServer, table->_serverName)) {
            return wrong(Keys::kServer);
        }
        if (!ReadMember(root, Keys::kInstructions, table->_instructions)) {
            return wrong(Keys::kInstructions);
        }
        if (!ReadMember(root, Keys::kScriptGuide, table->_scriptGuide)) {
            return wrong(Keys::kScriptGuide);
        }

        const Optional<JsonView> tools = root.Find(Keys::kTools);
        if (!tools || !tools->IsArray()) {
            return wrong(Keys::kTools);
        }
        JsonWriter list(table->_toolsList);
        list.BeginObject();
        list.Key(Keys::kTools);
        list.BeginArray();
        for (const JsonView item : tools->Items()) {
            if (!ReadTool(item, table->_tools.emplace_back(), list)) {
                return wrong(Keys::kTools);
            }
        }
        list.EndArray();
        list.EndObject();

        const auto readTexts = [&root](StringView key, Vector<Text>& out) {
            const Optional<JsonView> object = root.Find(key);
            if (!object || !object->IsObject()) {
                return false;
            }
            for (const JsonMember member : object->Members()) {
                Text& text = out.emplace_back();
                if (!member.key.ReadText(text.key) || !member.value.ReadText(text.value)) {
                    return false;
                }
            }
            return true;
        };
        if (!readTexts(Keys::kGuide, table->_guide)) {
            return wrong(Keys::kGuide);
        }
        for (const Text& topic : table->_guide) {
            // The protocol answers this one itself
            if (StringView(topic.key) == kMcpAppTopic) {
                return wrong(Keys::kGuide);
            }
            table->AddTopicName(topic.key);
        }
        if (!readTexts(Keys::kHints, table->_hints)) {
            return wrong(Keys::kHints);
        }
        // Optional: without recipes the guide is served whole only
        if (const Optional<JsonView> recipes = root.Find(Keys::kRecipes)) {
            if (!recipes->IsArray()) {
                return wrong(Keys::kRecipes);
            }
            for (const JsonView item : recipes->Items()) {
                if (!ReadRecipe(item, table->_recipes.emplace_back())) {
                    return wrong(Keys::kRecipes);
                }
            }
        }
        // Optional, and after the recipes: a prompt's reads must name recipes of the table
        if (const Optional<JsonView> prompts = root.Find(Keys::kPrompts)) {
            if (!prompts->IsArray()) {
                return wrong(Keys::kPrompts);
            }
            for (const JsonView item : prompts->Items()) {
                McpPrompt& prompt = table->_prompts.emplace_back();
                if (!ReadPrompt(*table, item, prompt)) {
                    return wrong(Keys::kPrompts);
                }
                const auto sameName = [&prompt](const McpPrompt& other) { return other.name == prompt.name; };
                if (std::count_if(table->_prompts.begin(), table->_prompts.end(), sameName) > 1) {
                    return wrong(Keys::kPrompts);
                }
            }
            WritePromptsList(table->_prompts, table->_promptsList);
        }
        return table;
    }

    std::expected<IntrusivePtr<McpTable>, String> McpTable::LoadEngine(const FileSystem& fileSystem, const McpAppIdentity& identity) {
        const Vector<Path> layers = fileSystem.GetMountLayers(MountPoints::assets);
        if (layers.empty()) {
            return std::unexpected(String("no assets folder is mounted, so there is no MCP table"));
        }
        const Path file = layers.front() / kTableFile;
        const auto text = ReadTextFile(file.View());
        if (!text) {
            return std::unexpected(text.error());
        }
        auto table = Parse(*text);
        if (!table) {
            return table;
        }
        AddProgramLine((*table)->_instructions, identity.name);
        (*table)->_appIdentity = identity;
        if (const Path file = FindMcpAppGuide(fileSystem); !file.Empty()) {
            if (auto guide = ReadMcpAppGuide(file, **table)) {
                (*table)->AddAppGuide(std::move(*guide));
            } else {
                // A mistake of the app's file does not take the editor's tools away
                LOG_ERROR("[MCP] the app's guide {} is left out: {}", file.View(), guide.error());
                (*table)->_appGuideError = Format("{}: {}", kMcpAppGuideFile, guide.error());
            }
        }
        return table;
    }

    void McpTable::AddTopicName(const String& topic) {
        if (!_topicNames.empty()) {
            _topicNames.append(", ");
        }
        _topicNames.append(topic);
        _topics.push_back(topic);
    }

    void McpTable::AddAppGuide(McpAppGuide&& guide) {
        _appTopics = std::move(guide.topics);
        for (const McpAppTopic& topic : _appTopics) {
            AddTopicName(topic.topic);
        }
        // Behind the engine's, so that the engine's win a tie of `howto`
        for (McpRecipe& recipe : guide.recipes) {
            _recipes.push_back(std::move(recipe));
        }
    }

    const McpTool* McpTable::FindTool(StringView name) const {
        for (const McpTool& tool : _tools) {
            if (StringView(tool.name) == name) {
                return &tool;
            }
        }
        return nullptr;
    }

    const String* McpTable::FindTopic(StringView topic) const {
        for (const Text& entry : _guide) {
            if (StringView(entry.key) == topic) {
                return &entry.value;
            }
        }
        for (const McpAppTopic& entry : _appTopics) {
            if (StringView(entry.topic) == topic) {
                return &entry.text;
            }
        }
        return nullptr;
    }

    const McpPrompt* McpTable::FindPrompt(StringView name) const {
        for (const McpPrompt& prompt : _prompts) {
            if (StringView(prompt.name) == name) {
                return &prompt;
            }
        }
        return nullptr;
    }

    const McpRecipe* McpTable::FindRecipe(StringView topic, StringView recipe) const {
        for (const McpRecipe& entry : _recipes) {
            if (StringView(entry.topic) == topic && StringView(entry.recipe) == recipe) {
                return &entry;
            }
        }
        for (const McpRecipe& entry : _recipes) {
            if (StringView(entry.topic) == topic && AsciiText::EqualsIgnoreCase(entry.title, recipe)) {
                return &entry;
            }
        }
        return nullptr;
    }

    const String* McpTable::FindHint(StringView code) const {
        for (const Text& entry : _hints) {
            if (StringView(entry.key) == code) {
                return &entry.value;
            }
        }
        return nullptr;
    }

}  // namespace BECore
