#include "StateDumpFile.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/StringXmlWriter.h>
#include <BECore/File/File.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Utils/EngineVersion.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr const char* kRootName = "stateDump";
        constexpr const char* kUnsavedName = "unsaved";
        constexpr const char* kRowName = "row";

        constexpr const char* kVersionAttribute = "version";
        constexpr const char* kAppAttribute = "app";
        constexpr const char* kEngineVersionAttribute = "engineVersion";
        constexpr const char* kWhatAttribute = "what";
        constexpr const char* kWhyAttribute = "why";

        constexpr StringView kRootAttributes[] = {kVersionAttribute, kAppAttribute, kEngineVersionAttribute, kContentVersionAttribute};
        constexpr StringView kRowAttributes[] = {kWhatAttribute, kWhyAttribute};
        constexpr StringView kParts[] = {kStateDumpScenesPart, kStateDumpClockPart, kStateDumpVarsPart, kStateDumpWindowsPart, kStateDumpAppPart};

        /// A value that is whitespace alone and is the whole text of its element stays one
        constexpr unsigned kParseFlags = pugi::parse_default | pugi::parse_fragment | pugi::parse_ws_pcdata_single;
        constexpr unsigned kWriteFlags = pugi::format_indent | pugi::format_no_declaration;

        /// The nesting of a whole document, found without recursion and ahead of everything that recurses over it
        class DepthCheck final : public pugi::xml_tree_walker {
        public:
            bool for_each(pugi::xml_node& node) override {
                if (node.type() != pugi::node_element) {
                    return true;
                }
                // depth() is 0 for the children of the walked document
                const size_t level = static_cast<size_t>(depth());
                if (level >= kMaxStateDumpXmlDepth) {
                    return false;
                }
                const size_t above = level == 0 ? 0 : _nodesAt[level - 1];
                _nodesAt[level] = above + (node.name() == kNodeElementName ? 1u : 0u);
                return _nodesAt[level] <= kMaxStateDumpNodeDepth;
            }

        private:
            Array<size_t, kMaxStateDumpXmlDepth> _nodesAt{};  // the <node> elements from the root down to the open element of that level
        };

        std::expected<void, StateDumpError> CheckDepth(pugi::xml_document& document) {
            DepthCheck check;
            if (!document.traverse(check)) {
                return RefuseStateDump(Format("the dump is nested deeper than {} elements or {} nodes", kMaxStateDumpXmlDepth, kMaxStateDumpNodeDepth));
            }
            return {};
        }

        std::expected<void, StateDumpError> CheckElement(pugi::xml_node child, pugi::xml_node parent) {
            if (child.type() != pugi::node_element) {
                return RefuseStateDump(Format("<{}> holds a text", parent.name()));
            }
            return {};
        }

        /// A number of the file that this build has to share with the writer of the dump
        std::expected<void, StateDumpError> CheckNumber(pugi::xml_node root, StringView attribute, uint32_t expected, StringView what) {
            const pugi::xml_attribute found = root.attribute(attribute.data());
            if (!found) {
                return RefuseStateDump(Format("<{}> has no '{}'", kRootName, attribute));
            }
            uint32_t value = 0;
            if (StrictText::ParseNumber(StringView{found.value()}, value) != StrictText::Status::Ok) {
                return RefuseStateDump(Format("'{}' of <{}> is not a number: '{}'", attribute, kRootName, QuoteStateDumpText(found.value())));
            }
            if (value != expected) {
                return RefuseStateDump(Format("the dump has {} version {}, this build reads {}", what, value, expected), StateDumpErrorKind::VersionMismatch);
            }
            return {};
        }

        std::expected<void, StateDumpError> CheckName(pugi::xml_node root, const char* attribute, StringView expected, StringView what) {
            const pugi::xml_attribute found = root.attribute(attribute);
            if (!found) {
                return RefuseStateDump(Format("<{}> has no '{}'", kRootName, attribute));
            }
            if (found.value() != expected) {
                return RefuseStateDump(Format("the dump was made {} '{}', this is '{}'", what, QuoteStateDumpText(found.value()), expected), StateDumpErrorKind::VersionMismatch);
            }
            return {};
        }

        std::expected<void, StateDumpError> CheckStamps(pugi::xml_node root, StringView app) {
            // The format first: another one may stamp a dump differently
            if (auto checked = CheckNumber(root, kVersionAttribute, kStateDumpVersion, "format"); !checked) {
                return checked;
            }
            if (auto checked = CheckName(root, kEngineVersionAttribute, kEngineVersion, "by engine"); !checked) {
                return checked;
            }
            if (auto checked = CheckNumber(root, kContentVersionAttribute, kContentVersion, "content"); !checked) {
                return checked;
            }
            if (auto checked = CheckName(root, kAppAttribute, app, "by the app"); !checked) {
                return checked;
            }
            return CheckStateDumpAttributes(root, kRootAttributes);
        }

        std::expected<void, StateDumpError> ReadUnsaved(pugi::xml_node unsaved, Vector<StateDumpUnsaved>& rows) {
            if (auto checked = CheckStateDumpAttributes(unsaved, {}); !checked) {
                return checked;
            }
            for (const pugi::xml_node row : unsaved.children()) {
                if (auto checked = CheckElement(row, unsaved); !checked) {
                    return checked;
                }
                if (StringView{row.name()} != kRowName || row.first_child()) {
                    return RefuseStateDump(Format("<{}> holds something but empty <{}> elements", kUnsavedName, kRowName));
                }
                if (auto checked = CheckStateDumpAttributes(row, kRowAttributes); !checked) {
                    return checked;
                }
                rows.push_back({row.attribute(kWhatAttribute).value(), row.attribute(kWhyAttribute).value()});
            }
            return {};
        }

    }  // namespace

    String QuoteStateDumpText(StringView text) {
        String quoted(text.data(), eastl::min(text.size(), ReaderLimits::kMaxQuotedValueBytes));
        eastl::replace_if(quoted.begin(), quoted.end(), [](char symbol) { return static_cast<unsigned char>(symbol) < ' '; }, '?');
        if (quoted.size() < text.size()) {
            quoted += "...";
        }
        return quoted;
    }

    std::expected<void, StateDumpError> CheckStateDumpAttributes(pugi::xml_node element, Span<const StringView> names) {
        for (const StringView name : names) {
            const auto count = eastl::count_if(element.attributes_begin(), element.attributes_end(), [name](pugi::xml_attribute attribute) { return attribute.name() == name; });
            if (count != 1) {
                return RefuseStateDump(Format("<{}> has {} '{}'", element.name(), count == 0 ? "no" : "more than one", name));
            }
        }
        for (const pugi::xml_attribute attribute : element.attributes()) {
            if (eastl::find(names.begin(), names.end(), StringView{attribute.name()}) == names.end()) {
                return RefuseStateDump(Format("<{}> has the unknown attribute '{}'", element.name(), QuoteStateDumpText(attribute.name())));
            }
        }
        return {};
    }

    bool IsStateDumpPath(StringView path) {
        if (path.size() <= kStateDumpExtension.size() || path.substr(path.size() - kStateDumpExtension.size()) != kStateDumpExtension) {
            return false;
        }
        const char before = path[path.size() - kStateDumpExtension.size() - 1];
        return before != '/' && before != '\\';
    }

    std::expected<String, StateDumpError> SerializeStateDump(const StateDump& dump) {
        pugi::xml_document document;
        pugi::xml_node root = document.append_child(kRootName);
        root.append_attribute(kVersionAttribute).set_value(kStateDumpVersion);
        root.append_attribute(kAppAttribute).set_value(dump.app.c_str());
        root.append_attribute(kEngineVersionAttribute).set_value(BE_ENGINE_VERSION_STRING);
        root.append_attribute(kContentVersionAttribute.data()).set_value(kContentVersion);

        pugi::xml_node unsaved = root.append_child(kUnsavedName);
        for (const StateDumpUnsaved& row : dump.unsaved) {
            pugi::xml_node rowEl = unsaved.append_child(kRowName);
            rowEl.append_attribute(kWhatAttribute).set_value(row.what.c_str());
            rowEl.append_attribute(kWhyAttribute).set_value(row.why.c_str());
        }
        for (const pugi::xml_node part : dump.body.children()) {
            root.append_copy(part);
        }

        if (const auto checked = CheckDepth(document); !checked) {
            return std::unexpected(checked.error());
        }
        StringXmlWriter writer;
        document.save(writer, "  ", kWriteFlags, pugi::encoding_utf8);
        if (writer.text.size() > kMaxStateDumpBytes) {
            return RefuseStateDump(Format("the dump is {} bytes, more than the {} a dump may be", writer.text.size(), kMaxStateDumpBytes));
        }
        return eastl::move(writer.text);
    }

    std::expected<StateDump, StateDumpError> ParseStateDump(Span<const uint8_t> bytes, StringView app) {
        if (bytes.size() > kMaxStateDumpBytes) {
            return RefuseStateDump(Format("the file is over the {} bytes a dump may be", kMaxStateDumpBytes));
        }
        pugi::xml_document document;
        const pugi::xml_parse_result parsed = document.load_buffer(bytes.data(), bytes.size(), kParseFlags, pugi::encoding_utf8);
        if (!parsed) {
            return RefuseStateDump(Format("the file is not XML: {} at byte {}", parsed.description(), parsed.offset));
        }
        if (const auto checked = CheckDepth(document); !checked) {
            return std::unexpected(checked.error());
        }
        const pugi::xml_node root = document.first_child();
        if (StringView{root.name()} != kRootName || root.next_sibling()) {
            return RefuseStateDump(Format("the file is not one <{}> element", kRootName));
        }
        if (const auto checked = CheckStamps(root, app); !checked) {
            return std::unexpected(checked.error());
        }

        const pugi::xml_node unsaved = root.first_child();
        if (StringView{unsaved.name()} != kUnsavedName) {
            return RefuseStateDump(Format("<{}> does not start with <{}>", kRootName, kUnsavedName));
        }
        StateDump dump;
        dump.app.assign(app.data(), app.size());
        if (const auto read = ReadUnsaved(unsaved, dump.unsaved); !read) {
            return std::unexpected(read.error());
        }
        for (pugi::xml_node part = unsaved.next_sibling(); part; part = part.next_sibling()) {
            if (const auto checked = CheckElement(part, root); !checked) {
                return std::unexpected(checked.error());
            }
            if (eastl::find(eastl::begin(kParts), eastl::end(kParts), StringView{part.name()}) == eastl::end(kParts)) {
                return RefuseStateDump(Format("<{}> has the unknown element <{}>", kRootName, QuoteStateDumpText(part.name())));
            }
            if (dump.body.child(part.name())) {
                return RefuseStateDump(Format("<{}> has more than one <{}>", kRootName, part.name()));
            }
            dump.body.append_copy(part);
        }
        return dump;
    }

    std::expected<void, StateDumpError> WriteStateDump(StringView path, const StateDump& dump) {
        if (!IsStateDumpPath(path)) {
            return RefuseStateDump(Format("'{}' is not the name of a dump file: it has to end in {}", path, kStateDumpExtension));
        }
        const auto text = SerializeStateDump(dump);
        if (!text) {
            return std::unexpected(text.error());
        }
        if (auto written = WriteFileAtomically(path, StringView{text->data(), text->size()}); !written) {
            return RefuseStateDump(eastl::move(written.error()), StateDumpErrorKind::Disk);
        }
        return {};
    }

    std::expected<StateDump, StateDumpError> ReadStateDump(StringView path, StringView app) {
        if (!IsStateDumpPath(path)) {
            return RefuseStateDump(Format("'{}' is not the name of a dump file: it has to end in {}", path, kStateDumpExtension));
        }
        // Asked first: a file that is too large is a bad dump, not a disk that failed
        if (const Optional<FileInfo> info = GetFileInfo(path); info && info->size > kMaxStateDumpBytes) {
            return RefuseStateDump(Format("the file is over the {} bytes a dump may be", kMaxStateDumpBytes));
        }
        auto bytes = ReadFileBytes(path, kMaxStateDumpBytes);
        if (!bytes) {
            return RefuseStateDump(eastl::move(bytes.error()), StateDumpErrorKind::Disk);
        }
        return ParseStateDump({bytes->data(), bytes->size()}, app);
    }

}  // namespace BECore
