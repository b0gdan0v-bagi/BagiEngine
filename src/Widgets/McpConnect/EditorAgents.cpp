#include "EditorAgents.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/Feedback/ToastEvents.h>
#include <initializer_list>

namespace BECore {

    namespace {

        constexpr StringView kRootElement = "root";
        constexpr StringView kAgentElement = "agent";
        constexpr StringView kArgumentElement = "arg";
        constexpr StringView kSetupElement = "setup";
        constexpr StringView kCommandElement = "command";
        constexpr StringView kCommentElement = "comment";

        constexpr StringView kKeyAttribute = "key";
        constexpr StringView kLabelAttribute = "label";
        constexpr StringView kProgramAttribute = "program";
        constexpr StringView kValueAttribute = "value";
        constexpr StringView kIfHelpAttribute = "ifHelp";

        constexpr StringView kUrlMark = "${url}";
        constexpr StringView kHintMark = "${hint}";

        /// What a comment may hold besides text
        constexpr StringView kCommentBreaks = "\n\t";

        using Problem = std::expected<void, String>;

        bool IsKeyCharacter(char letter) {
            return (letter >= 'a' && letter <= 'z') || AsciiText::IsDigit(letter) || letter == '_' || letter == '-';
        }

        bool IsProgramCharacter(char letter) {
            return AsciiText::IsNameCharacter(letter) || letter == '.';
        }

        bool IsIfHelpCharacter(char letter) {
            return IsProgramCharacter(letter) || letter == '=';
        }

        bool IsAll(StringView text, bool (*is)(char)) {
            return !text.empty() && std::all_of(text.begin(), text.end(), is);
        }

        String Quoted(StringView text) {
            return Utf8::QuotableText(text, kMaxEditorAgentLabelBytes);
        }

        Problem CheckAttributes(pugi::xml_node node, std::initializer_list<StringView> known) {
            for (const pugi::xml_attribute attribute : node.attributes()) {
                if (std::find(known.begin(), known.end(), StringView(attribute.name())) == known.end()) {
                    return std::unexpected(Format("<{}> has an unknown attribute '{}'", node.name(), Quoted(attribute.name())));
                }
            }
            return {};
        }

        /// The child elements of @p node; a comment of the XML is none, and text of its own is an error
        std::expected<Vector<pugi::xml_node>, String> ElementsOf(pugi::xml_node node) {
            Vector<pugi::xml_node> elements;
            for (const pugi::xml_node child : node.children()) {
                if (child.type() == pugi::node_element) {
                    elements.push_back(child);
                } else if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
                    return std::unexpected(Format("<{}> takes no text", node.name()));
                }
            }
            return elements;
        }

        /// The text of @p node, its plain and CDATA pieces joined
        std::expected<String, String> TextOf(pugi::xml_node node) {
            String text;
            for (const pugi::xml_node child : node.children()) {
                if (child.type() == pugi::node_element) {
                    return std::unexpected(Format("<{}> has an unknown child <{}>", node.name(), Quoted(child.name())));
                }
                if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
                    text.append(child.value());
                }
            }
            return text;
        }

        std::expected<String, String> ReadLabel(pugi::xml_node node) {
            const StringView label(node.attribute(kLabelAttribute.data()).value());
            if (label.empty() || label.size() > kMaxEditorAgentLabelBytes || Utf8::HasControlCharacter(label)) {
                return std::unexpected(Format("<{}> needs a label of 1 to {} bytes with no control character", node.name(), kMaxEditorAgentLabelBytes));
            }
            return String(label);
        }

        Problem ReadArgument(pugi::xml_node node, EditorAgent& agent) {
            if (const Problem known = CheckAttributes(node, {kValueAttribute, kIfHelpAttribute}); !known) {
                return known;
            }
            if (node.first_child()) {
                return std::unexpected(String("<arg> takes no child and no text"));
            }
            const pugi::xml_attribute value = node.attribute(kValueAttribute.data());
            if (!value || Utf8::HasControlCharacter(value.value())) {
                return std::unexpected(String("<arg> needs a value with no control character"));
            }
            EditorAgentArgument argument;
            argument.value = value.value();
            if (const pugi::xml_attribute ifHelp = node.attribute(kIfHelpAttribute.data())) {
                argument.ifHelp = ifHelp.value();
                if (!IsAll(argument.ifHelp, &IsIfHelpCharacter)) {
                    return std::unexpected(String("ifHelp is letters, digits, '_', '.', '=' or '-'"));
                }
                const bool differs =
                    std::any_of(agent.arguments.begin(), agent.arguments.end(), [&argument](const EditorAgentArgument& other) { return !other.ifHelp.empty() && other.ifHelp != argument.ifHelp; });
                if (differs) {
                    return std::unexpected(String("the arguments have two different ifHelp texts, one agent takes one"));
                }
            }
            agent.arguments.push_back(std::move(argument));
            return {};
        }

        bool HasControlInLines(StringView text) {
            while (!text.empty()) {
                const size_t end = text.find_first_of(kCommentBreaks);
                if (Utf8::HasControlCharacter(text.substr(0, end))) {
                    return true;
                }
                text = end == StringView::npos ? StringView() : text.substr(end + 1);
            }
            return false;
        }

        Problem ReadSetupPart(pugi::xml_node node, EditorAgentSetup& setup) {
            const StringView name(node.name());
            if (name != kCommandElement && name != kCommentElement) {
                return std::unexpected(Format("<setup> has an unknown child <{}>", Quoted(name)));
            }
            if (const Problem known = CheckAttributes(node, {}); !known) {
                return known;
            }
            std::expected<String, String> text = TextOf(node);
            if (!text) {
                return std::unexpected(std::move(text.error()));
            }
            EditorAgentSetupPart part;
            part.kind = name == kCommandElement ? EditorAgentSetupPartKind::Command : EditorAgentSetupPartKind::Comment;
            part.text = std::move(*text);
            if (part.kind == EditorAgentSetupPartKind::Command && (part.text.empty() || Utf8::HasControlCharacter(part.text))) {
                return std::unexpected(String("<command> is one line that is not empty"));
            }
            if (part.kind == EditorAgentSetupPartKind::Comment && HasControlInLines(part.text)) {
                return std::unexpected(String("<comment> takes no control character besides line breaks and tabs"));
            }
            setup.parts.push_back(std::move(part));
            return {};
        }

        Problem ReadSetup(pugi::xml_node node, EditorAgent& agent) {
            if (agent.setup) {
                return std::unexpected(String("there are two <setup> elements"));
            }
            if (const Problem known = CheckAttributes(node, {kLabelAttribute}); !known) {
                return known;
            }
            EditorAgentSetup setup;
            setup.label = agent.label;
            if (node.attribute(kLabelAttribute.data())) {
                std::expected<String, String> label = ReadLabel(node);
                if (!label) {
                    return std::unexpected(std::move(label.error()));
                }
                setup.label = std::move(*label);
            }
            const std::expected<Vector<pugi::xml_node>, String> parts = ElementsOf(node);
            if (!parts) {
                return std::unexpected(parts.error());
            }
            for (const pugi::xml_node part : *parts) {
                if (const Problem read = ReadSetupPart(part, setup); !read) {
                    return read;
                }
            }
            agent.setup = std::move(setup);
            return {};
        }

        /// The entry of @p node, whose key @p key is checked already
        std::expected<EditorAgent, String> ReadAgent(pugi::xml_node node, StringView key) {
            if (const Problem known = CheckAttributes(node, {kKeyAttribute, kLabelAttribute, kProgramAttribute}); !known) {
                return std::unexpected(known.error());
            }
            EditorAgent agent;
            std::expected<String, String> label = ReadLabel(node);
            if (!label) {
                return std::unexpected(std::move(label.error()));
            }
            agent.label = std::move(*label);
            const StringView program(node.attribute(kProgramAttribute.data()).value());
            if (!IsAll(program, &IsProgramCharacter) || !(AsciiText::IsAlpha(program.front()) || AsciiText::IsDigit(program.front()))) {
                return std::unexpected(String("program is a bare name: letters, digits, '_', '.' or '-', a letter or a digit first"));
            }
            agent.program = program;
            const std::expected<Vector<pugi::xml_node>, String> children = ElementsOf(node);
            if (!children) {
                return std::unexpected(children.error());
            }
            for (const pugi::xml_node child : *children) {
                const StringView name(child.name());
                if (name != kArgumentElement && name != kSetupElement) {
                    return std::unexpected(Format("<agent> has an unknown child <{}>", Quoted(name)));
                }
                if (const Problem read = name == kArgumentElement ? ReadArgument(child, agent) : ReadSetup(child, agent); !read) {
                    return std::unexpected(read.error());
                }
            }
            // Only a name from a whole and good entry goes into the pool
            agent.key = PoolString::Intern(key);
            return agent;
        }

        const EditorAgent* FindAgent(const Vector<EditorAgent>& agents, StringView key) {
            const auto found = std::find_if(agents.begin(), agents.end(), [key](const EditorAgent& agent) { return agent.key.ToStringView() == key; });
            return found == agents.end() ? nullptr : &*found;
        }

    }  // namespace

    Vector<EditorAgent> ParseEditorAgents(StringView text, StringView fileName, Vector<String>& problems) {
        Vector<EditorAgent> agents;
        XmlDocument document;
        if (!document.LoadFromString(text)) {
            problems.push_back(Format("{}: is not a readable XML document", fileName));
            return agents;
        }
        const pugi::xml_node root = document.GetRoot().GetPugiNode();
        if (StringView(root.name()) != kRootElement) {
            problems.push_back(Format("{}: the root element is not <{}>", fileName, kRootElement));
            return agents;
        }
        size_t position = 0;
        for (const pugi::xml_node node : root.children()) {
            if (node.type() != pugi::node_element) {
                continue;
            }
            ++position;
            if (StringView(node.name()) != kAgentElement) {
                problems.push_back(Format("{}: entry {}: <{}> is not <{}>", fileName, position, Quoted(node.name()), kAgentElement));
                continue;
            }
            const StringView key(node.attribute(kKeyAttribute.data()).value());
            if (key.empty()) {
                problems.push_back(Format("{}: entry {}: has no key", fileName, position));
                continue;
            }
            const auto refuse = [&](StringView reason) { problems.push_back(Format("{}: agent '{}': {}", fileName, Quoted(key), reason)); };
            if (key.size() > kMaxEditorAgentKeyBytes || !IsAll(key, &IsKeyCharacter)) {
                refuse(Format("a key is 1 to {} of a-z, 0-9, '_' and '-'", kMaxEditorAgentKeyBytes));
            } else if (key == EditorAgentKeys::shell.View()) {
                refuse("this key is the Shell's");
            } else if (FindAgent(agents, key) != nullptr) {
                refuse("the key is in the file already");
            } else if (std::expected<EditorAgent, String> agent = ReadAgent(node, key)) {
                agents.push_back(std::move(*agent));
            } else {
                refuse(agent.error());
            }
        }
        return agents;
    }

    Vector<EditorAgent> MergeEditorAgents(Vector<EditorAgent> shipped, Vector<EditorAgent> user) {
        for (EditorAgent& agent : user) {
            const auto same = std::find_if(shipped.begin(), shipped.end(), [&agent](const EditorAgent& other) { return other.key == agent.key; });
            if (same == shipped.end()) {
                shipped.push_back(std::move(agent));
            } else {
                *same = std::move(agent);
            }
        }
        return shipped;
    }

    String ExpandEditorAgentText(StringView value, StringView url, Optional<StringView> hint) {
        String expanded;
        while (!value.empty()) {
            const size_t mark = std::min(value.find('$'), value.size());
            expanded.append(value.data(), mark);
            value.remove_prefix(mark);
            if (value.starts_with(kUrlMark)) {
                expanded.append(url.data(), url.size());
                value.remove_prefix(kUrlMark.size());
            } else if (hint && value.starts_with(kHintMark)) {
                expanded.append(hint->data(), hint->size());
                value.remove_prefix(kHintMark.size());
            } else if (!value.empty()) {
                expanded.push_back(value.front());
                value.remove_prefix(1);
            }
        }
        return expanded;
    }

    Path ShippedEditorAgentsFile(const FileSystem& files) {
        const Vector<Path>& roots = files.GetContentRoots();
        // The engine's root is added first
        return roots.empty() ? Path() : roots.front() / "config" / kEditorAgentsFileName;
    }

    void EditorAgentCatalog::Refresh(const Path& userFile) {
        const Path shippedFile = _shippedFile ? *_shippedFile : ShippedEditorAgentsFile(CoreManager::GetFileSystem());
        Source shipped = Read(shippedFile);
        Source user = Read(userFile);
        if (_version != 0 && shipped == _shipped && user == _user) {
            return;
        }
        _shipped = std::move(shipped);
        _user = std::move(user);
        Vector<String> problems;
        Vector<EditorAgent> engine = Parse(_shipped, shippedFile, problems);
        _agents = MergeEditorAgents(std::move(engine), Parse(_user, userFile, problems));
        ++_version;
        for (const String& problem : problems) {
            LOG_WARNING("[EditorAgents] {}", problem);
        }
        if (!problems.empty()) {
            EditorToastEvent::Emit(ToastLevel::Warning, problems.front());
        }
    }

    const EditorAgent* EditorAgentCatalog::Find(StringView key) const {
        return FindAgent(_agents, key);
    }

    EditorAgentCatalog::Source EditorAgentCatalog::Read(const Path& file) {
        Source source;
        if (!file.Empty() && IsRegularFile(file.View())) {
            source.found = true;
            source.bytes = XmlDocument::ReadFileBytes(file);
        }
        return source;
    }

    Vector<EditorAgent> EditorAgentCatalog::Parse(const Source& source, const Path& file, Vector<String>& problems) {
        if (!source.found) {
            return {};
        }
        if (!source.bytes) {
            problems.push_back(Format("{}: cannot be read", file.View()));
            return {};
        }
        return ParseEditorAgents(*source.bytes, file.View(), problems);
    }

}  // namespace BECore
