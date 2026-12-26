#include "ExportTouch.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/Utils/AsciiText.h>
#include <EASTL/sort.h>
#include <Widgets/Export/ExportProject.h>

namespace BECore {

    namespace {

        constexpr StringView kInputMap = "config/InputActions.xml";
        constexpr StringView kContentFolders[] = {"config", "assets"};
        constexpr StringView kScriptSuffixes[] = {".luau", ".lua"};
        constexpr StringView kXmlSuffixes[] = {".xml"};
        /// The mouse button a finger is (src/Modules/BECore/Input/CLAUDE.md, "Pointers and touch")
        constexpr StringView kFingerButton = "left";
        /// The on-screen controls: a button and a stick feed a name of the input map, a look area the movement of the mouse
        constexpr StringView kTouchButton = "UITouchButtonComponent";
        constexpr StringView kTouchStick = "UITouchStickComponent";
        constexpr StringView kTouchLook = "UITouchLookComponent";
        /// What takes a press: the UI components that make their element a target or read the pointer (MakesInteractive, TakesPointer) and the scene components that
        /// hold a press. A bare PointerTargetComponent takes none
        constexpr StringView kPressComponents[] = {"UIInputClicker",
                                                   "UIToggleComponent",
                                                   "UISliderComponent",
                                                   "UITextFieldComponent",
                                                   "UIWindowButtonComponent",
                                                   "UITableColumnComponent",
                                                   "UIChartComponent",
                                                   "ClickableComponent",
                                                   "Clickable3DComponent",
                                                   "ItemGesturesComponent",
                                                   "RmlUiDocumentComponent",
                                                   kTouchButton,
                                                   kTouchStick,
                                                   kTouchLook};
        /// The element types that take a press with no component and no attribute
        constexpr StringView kPressElements[] = {"UIDropdown", "UITreeView"};

        bool Contains(Span<const StringView> values, StringView value) {
            return eastl::find(values.begin(), values.end(), value) != values.end();
        }

        bool Contains(const Vector<String>& values, const String& value) {
            return eastl::find(values.begin(), values.end(), value) != values.end();
        }

        /// The files of the project's content with one of @p suffixes
        std::expected<Vector<Path>, String> ContentFiles(const Path& project, Span<const StringView> suffixes) {
            Vector<Path> files;
            for (const StringView name : kContentFolders) {
                const Path folder = project / name;
                if (!IsDirectory(folder)) {
                    continue;
                }
                const auto walked = WalkExportContent(folder, [&](const Path& relative, FileKind kind) -> std::expected<void, String> {
                    const String extension = AsciiText::ToLowerString(PathExtension(relative.View()));
                    if (kind == FileKind::File && Contains(suffixes, extension)) {
                        files.push_back(folder / relative);
                    }
                    return {};
                });
                if (!walked) {
                    return std::unexpected(walked.error());
                }
            }
            return files;
        }

        /// The position after the Lua long bracket (`[[`, `[==[`) that opens at @p pos; npos when none opens there or it is not closed
        size_t SkipLongBracket(StringView text, size_t pos) {
            if (pos >= text.size() || text[pos] != '[') {
                return StringView::npos;
            }
            size_t at = pos + 1;
            while (at < text.size() && text[at] == '=') {
                ++at;
            }
            if (at >= text.size() || text[at] != '[') {
                return StringView::npos;
            }
            String closing("]");
            closing.append(at - pos - 1, '=');
            closing.push_back(']');
            const size_t end = text.find(closing.data(), at + 1, closing.size());
            return end == StringView::npos ? StringView::npos : end + closing.size();
        }

        /// The position after the string that opens at @p pos; npos when it does not end
        size_t SkipQuoted(StringView text, size_t pos) {
            const char quote = text[pos];
            // Only an interpolated string goes on over a line
            const bool multiline = quote == '`';
            for (size_t at = pos + 1; at < text.size(); ++at) {
                if (text[at] == '\\') {
                    ++at;
                } else if (text[at] == quote) {
                    return at + 1;
                } else if (text[at] == '\n' && !multiline) {
                    break;
                }
            }
            return StringView::npos;
        }

        /// A call of a script that polls an action or an axis by the name written in it
        struct Polled {
            StringView name;
            bool axis = false;
            /// The position after the name's closing quote
            size_t end = 0;
        };

        /// `input:down("name")` or `input:axis('name')` at @p pos
        Optional<Polled> MatchPoll(StringView text, size_t pos) {
            const auto isWord = [](char letter) { return AsciiText::IsAlpha(letter) || AsciiText::IsDigit(letter) || letter == '_'; };
            const auto skipSpaces = [&]() {
                while (pos < text.size() && (text[pos] == ' ' || (text[pos] >= '\t' && text[pos] <= '\r'))) {
                    ++pos;
                }
            };
            const auto take = [&](StringView word) {
                if (!text.substr(pos).starts_with(word)) {
                    return false;
                }
                pos += word.size();
                return true;
            };
            if ((pos > 0 && isWord(text[pos - 1])) || !take("input")) {
                return {};
            }
            skipSpaces();
            if (!take(":")) {
                return {};
            }
            skipSpaces();
            Polled polled;
            if (take("axis")) {
                polled.axis = true;
            } else if (!take("down")) {
                return {};
            }
            skipSpaces();
            (void)take("(");
            skipSpaces();
            if (pos >= text.size() || (text[pos] != '"' && text[pos] != '\'')) {
                return {};
            }
            const char quote = text[pos++];
            const size_t start = pos;
            while (pos < text.size() && text[pos] != '"' && text[pos] != '\'' && text[pos] != '\\' && text[pos] != '\n') {
                ++pos;
            }
            if (pos == start || pos >= text.size() || text[pos] != quote) {
                return {};
            }
            polled.name = text.substr(start, pos - start);
            polled.end = pos + 1;
            return polled;
        }

        /// Comments and strings are passed over, so that a call inside one is none
        void ForEachPoll(StringView text, FunctionRef<void(const Polled&)> visit) {
            size_t pos = 0;
            while (pos < text.size()) {
                size_t end = StringView::npos;
                const char letter = text[pos];
                if (text.substr(pos).starts_with("--")) {
                    end = SkipLongBracket(text, pos + 2);
                    if (end == StringView::npos) {
                        end = eastl::min(text.find('\n', pos), text.size());
                    }
                } else if (letter == 'i') {
                    if (const Optional<Polled> polled = MatchPoll(text, pos)) {
                        visit(*polled);
                        end = polled->end;
                    }
                } else if (letter == '"' || letter == '\'' || letter == '`') {
                    end = SkipQuoted(text, pos);
                } else if (letter == '[') {
                    end = SkipLongBracket(text, pos);
                }
                pos = end == StringView::npos ? pos + 1 : end;
            }
        }

        /// Every element of the XML file at @p file; none of a file that is missing or does not parse
        void ForEachElement(const Path& file, FunctionRef<void(const pugi::xml_node&)> visit) {
            XmlDocument document;
            if (!document.LoadFromFile(file)) {
                return;
            }
            // A search that finds nothing is a walk over all of the document with no recursion
            (void)document.GetRoot().GetPugiNode().root().find_node([&visit](const pugi::xml_node& node) {
                if (node.type() == pugi::node_element) {
                    visit(node);
                }
                return false;
            });
        }

        struct InputMap {
            Vector<String> actions;
            Vector<String> axes;
            /// The actions a finger presses
            Vector<String> finger;
            /// The axes the mouse feeds, which take no value from a stick
            Vector<String> mouseAxes;
        };

        InputMap ReadInputMap(const Path& file) {
            InputMap map;
            ForEachElement(file, [&map](const pugi::xml_node& node) {
                if (const StringView action = node.attribute("action").value(); !action.empty()) {
                    map.actions.emplace_back(action.data(), action.size());
                    if (StringView(node.attribute("mouse").value()) == kFingerButton) {
                        map.finger.emplace_back(action.data(), action.size());
                    }
                }
                if (const StringView axis = node.attribute("axis").value(); !axis.empty()) {
                    map.axes.emplace_back(axis.data(), axis.size());
                    if (!StringView(node.attribute("mouse").value()).empty()) {
                        map.mouseAxes.emplace_back(axis.data(), axis.size());
                    }
                }
            });
            return map;
        }

        /// What the scenes, the node files and the screens give a finger
        struct TouchContent {
            /// Something a finger can press is there
            bool takesPress = false;
            /// The actions the touch buttons hold and the axes the touch sticks feed, as written
            Vector<String> actions;
            Vector<String> axes;
            /// A look area is there
            bool looks = false;
        };

        std::expected<TouchContent, String> ReadTouchContent(const Path& project) {
            const auto files = ContentFiles(project, kXmlSuffixes);
            if (!files) {
                return std::unexpected(files.error());
            }
            TouchContent content;
            for (const Path& file : *files) {
                ForEachElement(file, [&content](const pugi::xml_node& node) {
                    const StringView tag = node.name();
                    const StringView type = node.attribute("type").value();
                    const StringView interactive = node.attribute("interactive").value();
                    content.takesPress = content.takesPress || interactive == "true" || interactive == "1" || (tag == "component" && Contains(kPressComponents, type)) ||
                                         (tag == "element" && Contains(kPressElements, type));
                    const auto collect = [&node](const char* attribute, Vector<String>& names) {
                        if (const StringView name = node.attribute(attribute).value(); !name.empty()) {
                            names.emplace_back(name.data(), name.size());
                        }
                    };
                    if (tag == "component" && type == kTouchButton) {
                        collect("action", content.actions);
                    } else if (tag == "component" && type == kTouchStick) {
                        collect("axisX", content.axes);
                        collect("axisY", content.axes);
                    } else if (tag == "component" && type == kTouchLook) {
                        content.looks = true;
                    }
                });
            }
            return content;
        }

    }  // namespace

    std::expected<Vector<String>, String> FindExportWithoutTouch(const Path& project, const Path& engine) {
        const Path own = project / kInputMap;
        const Optional<FileInfo> info = GetFileInfo(own);
        const bool hasOwn = info && info->kind == FileKind::File;
        InputMap map = ReadInputMap(hasOwn ? own : engine / kInputMap);
        const auto content = ReadTouchContent(project);
        if (!content) {
            return std::unexpected(content.error());
        }
        // A control holds only a name the map in force has, and a stick no axis of the mouse
        for (const String& action : content->actions) {
            if (Contains(map.actions, action)) {
                map.finger.push_back(action);
            }
        }
        Vector<String> fed;
        for (const String& axis : content->axes) {
            if (Contains(map.axes, axis) && !Contains(map.mouseAxes, axis)) {
                fed.push_back(axis);
            }
        }
        if (content->looks) {
            fed.insert(fed.end(), map.mouseAxes.begin(), map.mouseAxes.end());
        }

        const auto scripts = ContentFiles(project, kScriptSuffixes);
        if (!scripts) {
            return std::unexpected(scripts.error());
        }
        Vector<String> names;
        for (const Path& script : *scripts) {
            const auto text = ReadTextFile(script);
            if (!text) {
                return std::unexpected(text.error());
            }
            ForEachPoll(*text, [&](const Polled& polled) {
                String name(polled.name.data(), polled.name.size());
                // A UIInputClicker sends the event of an action and holds nothing, so it does not stand in for what a script polls
                if (!Contains(polled.axis ? fed : map.finger, name)) {
                    names.push_back(eastl::move(name));
                }
            });
        }

        // The engine's map is not a sign that the project reads any of it
        if (hasOwn && !content->takesPress) {
            for (const String& action : map.actions) {
                if (!Contains(map.finger, action)) {
                    names.push_back(action);
                }
            }
            names.insert(names.end(), map.axes.begin(), map.axes.end());
        }

        eastl::sort(names.begin(), names.end());
        names.erase(eastl::unique(names.begin(), names.end()), names.end());
        return names;
    }

}  // namespace BECore
