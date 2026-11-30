#include "SceneNodeFiles.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/SchemaHash.h>
#include <BECore/Scene/SceneNodeInstance.h>

namespace BECore {

    namespace {

        // Same form as the names in the header: string_view over a literal, so `.data()` is null-terminated for pugixml
        constexpr StringView kScenesElement = "scenes";
        constexpr StringView kSceneElement = "scene";
        constexpr StringView kSceneNameAttribute = "name";
        constexpr char kRefSeparator = '/';

        bool IsRefChar(char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        }

        bool IsNodeOverrideAttribute(StringView name) {
            return std::find(kNodeOverrideAttributes.begin(), kNodeOverrideAttributes.end(), name) != kNodeOverrideAttributes.end();
        }

        /// One `<component>` of a reference and the component of the node file it is merged into
        struct ComponentOverride {
            pugi::xml_node source;
            pugi::xml_node target;
        };

        /// The `<component type="@p type">` of @p node, empty when there is none
        pugi::xml_node FindComponent(pugi::xml_node node, StringView type) {
            const pugi::xml_node components = node.child(kComponentsElementName.data());
            for (pugi::xml_node component = components.child(kComponentElementName.data()); component; component = component.next_sibling(kComponentElementName.data())) {
                if (StringView{component.attribute(kComponentTypeAttribute.data()).as_string()} == type) {
                    return component;
                }
            }
            return {};
        }

        /// A field written in both spellings in one override has no single winner; empty when fine, else the reason
        String CheckFieldSpelling(pugi::xml_node source, StringView type) {
            for (pugi::xml_attribute attr = source.first_attribute(); attr; attr = attr.next_attribute()) {
                if (StringView{attr.name()} != kComponentTypeAttribute && source.child(attr.name())) {
                    return Format("component '{}': field '{}' is written both as an attribute and as an element", type, attr.name());
                }
            }
            return {};
        }

        /// Checks the whole reference element and looks every component up in @p node, changing nothing
        bool CollectOverrides(pugi::xml_node node, pugi::xml_node reference, Vector<ComponentOverride>& overrides, String& error) {
            for (pugi::xml_attribute attr = reference.first_attribute(); attr; attr = attr.next_attribute()) {
                const StringView name = attr.name();
                if (name != kNodeRefAttribute && !IsNodeOverrideAttribute(name)) {
                    error = Format("attribute '{}' is not supported on a node reference", name);
                    return false;
                }
            }

            pugi::xml_node componentsEl;
            for (pugi::xml_node child = reference.first_child(); child; child = child.next_sibling()) {
                if (child.type() != pugi::node_element) {
                    continue;
                }
                if (StringView{child.name()} != kComponentsElementName) {
                    error = Format("element '{}' is not supported inside a node reference", child.name());
                    return false;
                }
                if (componentsEl) {
                    error = Format("a node reference has one '{}' element at most", kComponentsElementName);
                    return false;
                }
                componentsEl = child;
            }

            for (pugi::xml_node source = componentsEl.first_child(); source; source = source.next_sibling()) {
                if (source.type() != pugi::node_element) {
                    continue;
                }
                if (StringView{source.name()} != kComponentElementName) {
                    error = Format("element '{}' is not supported inside '{}'", source.name(), kComponentsElementName);
                    return false;
                }
                const StringView type = source.attribute(kComponentTypeAttribute.data()).as_string();
                if (type.empty()) {
                    error = Format("a '{}' of a node reference has no '{}'", kComponentElementName, kComponentTypeAttribute);
                    return false;
                }
                for (const ComponentOverride& seen : overrides) {
                    if (StringView{seen.source.attribute(kComponentTypeAttribute.data()).as_string()} == type) {
                        error = Format("component '{}' is overridden twice", type);
                        return false;
                    }
                }
                const pugi::xml_node target = FindComponent(node, type);
                if (!target) {
                    error = Format("node file has no component '{}'", type);
                    return false;
                }
                error = CheckFieldSpelling(source, type);
                if (!error.empty()) {
                    return false;
                }
                overrides.push_back({source, target});
            }
            return true;
        }

        void SetAttribute(pugi::xml_node node, const char* name, const char* value) {
            pugi::xml_attribute attr = node.attribute(name);
            if (!attr) {
                attr = node.append_attribute(name);
            }
            attr.set_value(value);
        }

        /// Writes the override's fields over @p target; each field is replaced whole, in the spelling of the override
        void MergeComponent(pugi::xml_node target, pugi::xml_node source) {
            for (pugi::xml_attribute attr = source.first_attribute(); attr; attr = attr.next_attribute()) {
                if (StringView{attr.name()} == kComponentTypeAttribute) {
                    continue;
                }
                while (target.remove_child(attr.name())) {
                }
                SetAttribute(target, attr.name(), attr.value());
            }

            for (pugi::xml_node field = source.first_child(); field; field = field.next_sibling()) {
                // One pass per distinct name: a repeated element is copied together with its first one
                if (field.type() != pugi::node_element || field.previous_sibling(field.name())) {
                    continue;
                }
                target.remove_attribute(field.name());
                const pugi::xml_node first = target.child(field.name());
                for (pugi::xml_node copy = field; copy; copy = copy.next_sibling(field.name())) {
                    if (first) {
                        target.insert_copy_before(copy, first);
                    } else {
                        target.append_copy(copy);
                    }
                }
                for (pugi::xml_node old = first; old;) {
                    const pugi::xml_node next = old.next_sibling(field.name());
                    target.remove_child(old);
                    old = next;
                }
            }
        }

        /// Parses @p file into @p out and checks that its document element is a node that is not a reference itself and, when
        /// @p versionLabel is not empty, that its content version is the engine's (the label names the file in the message)
        bool ReadNodeFile(const Path& file, pugi::xml_document& out, String& error, StringView versionLabel = {}) {
            const Optional<FileInfo> info = file.Empty() ? Optional<FileInfo>{} : GetFileInfo(file);
            if (!info || info->kind != FileKind::File) {
                error = info ? "the node file cannot be read: it is not a regular file" : "the node file does not exist";
                return false;
            }
            // load_file(const char*) is the ANSI code page on Windows, which a UTF-8 path is not
            const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(file);
            if (!bytes) {
                error = Format("the node file does not parse: {}", bytes.error());
                return false;
            }
            const pugi::xml_parse_result parsed = out.load_buffer(bytes->data(), bytes->size(), pugi::parse_default, pugi::encoding_auto);
            if (!parsed) {
                error = Format("the node file does not parse: {}", parsed.description());
                return false;
            }
            if (auto checked = CheckNodeFileRoot(out.document_element(), versionLabel); !checked) {
                error = std::move(checked.error());
                return false;
            }
            return true;
        }

        /// Reads the cooked node file @p file into @p out as the `<node>` element of the same node, so the overrides and the
        /// instantiation work on it as on a file written by hand. @p label names the file in the messages
        bool ReadNodeFileBinary(const Path& file, StringView label, pugi::xml_document& out, String& error) {
            BinaryDeserializer reader;
            if (!reader.LoadFromFile(file)) {
                const auto& errors = reader.GetErrors();
                error = Format("the node file '{}' is not a valid binary document: {}", label, errors.empty() ? StringView{"it cannot be read"} : StringView{errors.front().errorMessage});
                return false;
            }
            const auto stamp = CheckContentStamp(reader, label);
            if (!stamp) {
                error = stamp.error();
                return false;
            }
            if (stamp->rootType != kNodeRootType) {
                error = Format("the node file '{}' holds a '{}', not a '{}'", label, stamp->rootType, kNodeRootType);
                return false;
            }
            out.reset();
            AppendNodeElement(out, *DeserializeNode(reader, label), NodeWriteOptions{.keepUnsavedFields = true});
            return true;
        }

        /// What of a node file one layer holds: the path of its `.xml`, of its `.bin`, none or both
        struct NodeFileInLayer {
            Path xml;
            Path binary;
        };

        bool IsRegularFile(const Path& path) {
            const Optional<FileInfo> info = GetFileInfo(path);
            return info && info->kind == FileKind::File;
        }

        NodeFileInLayer FindInLayer(const Path& layer, StringView ref) {
            const Path stem = layer / ref;
            NodeFileInLayer found;
            const Path xml(Format("{}{}", stem.View(), kNodeFileExtension));
            const Path binary(Format("{}{}", stem.View(), kNodeBinaryExtension));
            if (IsRegularFile(xml)) {
                found.xml = xml;
            }
            if (IsRegularFile(binary)) {
                found.binary = binary;
            }
            return found;
        }

        /// What the highest layer of `config` that has @p ref holds of it; nothing when no layer has it
        NodeFileInLayer FindInLayers(const FileSystem& fs, StringView ref) {
            const Vector<Path> layers = fs.GetMountLayers(MountPoints::config);
            for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) {
                NodeFileInLayer found = FindInLayer(*layer, ref);
                if (!found.xml.Empty() || !found.binary.Empty()) {
                    return found;
                }
            }
            return {};
        }

        String BothFormsReason(const NodeFileInLayer& found) {
            return Format("'{}' and '{}' are both node files of one reference: keep one", found.xml.View(), found.binary.View());
        }

        Path FileOf(const Path& baseDirectory, StringView ref) {
            return baseDirectory / Format("{}{}", ref, kNodeFileExtension);
        }

        /// What one call of ExpandNodeReferences learned of one node file: the parsed document or why it failed. The
        /// document is read only (an instance copies its node), so references to one file share it
        struct CachedNodeFile {
            pugi::xml_document document;
            String error;  // empty when the file loaded
        };

        using NodeFileCache = HashMap<String, CachedNodeFile>;

        /// The file of @p ref as @p loader gives it, asked once per cache; the failure reason is kept as well
        const CachedNodeFile& LoadCached(NodeFileCache& cache, StringView ref, NodeFileLoaderRef loader) {
            if (const auto found = cache.find(ref); found != cache.end()) {
                return found->second;
            }
            CachedNodeFile& entry = cache[String{ref}];
            if (!loader(ref, entry.document, entry.error)) {
                if (entry.error.empty()) {
                    entry.error = "the node file cannot be loaded";
                }
            } else {
                entry.error.clear();
            }
            return entry;
        }

        /// The one implementation of a reference: puts a copy of the cached file's `<node>` into @p parent (before @p before,
        /// at the end when that is empty) and applies the overrides to the copy. On false nothing of it is left in @p parent.
        /// The copy goes straight into the document that keeps it: a `xml_document` of its own per reference would cost a page
        bool InsertInstance(pugi::xml_node reference, NodeFileCache& cache, NodeFileLoaderRef loader, bool markSource, pugi::xml_node parent, pugi::xml_node before, String& error) {
            const char* ref = reference.attribute(kNodeRefAttribute.data()).as_string();
            if (!IsValidNodeRef(ref)) {
                error = "not a valid reference (segments of letters, digits, '_' and '-' separated by '/')";
                return false;
            }

            const CachedNodeFile& file = LoadCached(cache, ref, loader);
            if (!file.error.empty()) {
                error = file.error;
                return false;
            }

            const pugi::xml_node source = file.document.document_element();
            pugi::xml_node node = before ? parent.insert_copy_before(source, before) : parent.append_copy(source);
            // The version is a fact about the file, not about the node in the live scene
            node.remove_attribute(kContentVersionAttribute.data());
            if (!ApplyNodeOverrides(node, reference, error)) {
                parent.remove_child(node);
                return false;
            }
            if (markSource) {
                SetAttribute(node, kNodeSourceAttribute.data(), ref);
            }
            return true;
        }

        void Fail(NodeExpansion& result, StringView scene, StringView ref, StringView reason) {
            result.errors.push_back(Format("scene '{}': node reference '{}': {}", scene, ref, reason));
        }

        void ExpandScene(pugi::xml_node sceneEl, NodeFileCache& cache, NodeFileLoaderRef loader, bool markSource, NodeExpansion& result) {
            const StringView sceneName = sceneEl.attribute(kSceneNameAttribute.data()).as_string();

            for (pugi::xml_node nodesEl = sceneEl.child(kNodesElementName.data()); nodesEl; nodesEl = nodesEl.next_sibling(kNodesElementName.data())) {
                pugi::xml_node next;
                for (pugi::xml_node el = nodesEl.child(kNodeElementName.data()); el; el = next) {
                    next = el.next_sibling(kNodeElementName.data());

                    const pugi::xml_attribute refAttr = el.attribute(kNodeRefAttribute.data());
                    if (!refAttr) {
                        continue;
                    }

                    String error;
                    if (InsertInstance(el, cache, loader, markSource, nodesEl, el, error)) {
                        ++result.expanded;
                    } else {
                        Fail(result, sceneName, refAttr.as_string(), error);
                    }
                    nodesEl.remove_child(el);
                }
            }
        }

    }  // namespace

    bool IsValidNodeRef(StringView ref) {
        if (ref.empty()) {
            return false;
        }
        size_t segmentLength = 0;
        for (const char c : ref) {
            if (c == kRefSeparator) {
                if (segmentLength == 0) {
                    return false;
                }
                segmentLength = 0;
            } else if (IsRefChar(c)) {
                ++segmentLength;
            } else {
                return false;
            }
        }
        return segmentLength != 0;
    }

    bool ApplyNodeOverrides(pugi::xml_node node, pugi::xml_node reference, String& error) {
        Vector<ComponentOverride> overrides;
        if (!CollectOverrides(node, reference, overrides, error)) {
            return false;
        }

        for (const StringView name : kNodeOverrideAttributes) {
            if (const pugi::xml_attribute attr = reference.attribute(name.data())) {
                SetAttribute(node, name.data(), attr.value());
            }
        }
        for (const ComponentOverride& item : overrides) {
            MergeComponent(item.target, item.source);
        }
        return true;
    }

    bool ExpandNodeReference(pugi::xml_node reference, NodeFileLoaderRef loader, bool markSource, pugi::xml_document& out, String& error) {
        out.reset();
        NodeFileCache cache;
        return InsertInstance(reference, cache, loader, markSource, out, {}, error);
    }

    NodeExpansion ExpandNodeReferences(pugi::xml_node configRoot, NodeFileLoaderRef loader, bool markSource) {
        NodeExpansion result;
        NodeFileCache cache;
        for (pugi::xml_node scenesEl = configRoot.child(kScenesElement.data()); scenesEl; scenesEl = scenesEl.next_sibling(kScenesElement.data())) {
            for (pugi::xml_node sceneEl = scenesEl.child(kSceneElement.data()); sceneEl; sceneEl = sceneEl.next_sibling(kSceneElement.data())) {
                ExpandScene(sceneEl, cache, loader, markSource, result);
            }
        }
        return result;
    }

    NodeFileLoader MakeDirectoryNodeLoader(Path baseDirectory) {
        return [baseDirectory = eastl::move(baseDirectory)](StringView ref, pugi::xml_document& out, String& error) {
            if (!IsValidNodeRef(ref)) {
                error = "not a valid reference";
                return false;
            }
            return ReadNodeFile(FileOf(baseDirectory, ref), out, error);
        };
    }

    NodeFileLoader MakeFileSystemNodeLoader(const FileSystem& fs) {
        return [&fs](StringView ref, pugi::xml_document& out, String& error) {
            if (!IsValidNodeRef(ref)) {
                error = "not a valid reference";
                return false;
            }
            const NodeFileInLayer found = FindInLayers(fs, ref);
            if (!found.xml.Empty() && !found.binary.Empty()) {
                error = BothFormsReason(found);
                return false;
            }
            if (!found.binary.Empty()) {
                return ReadNodeFileBinary(found.binary, Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeBinaryExtension), out, error);
            }
            const String virtualPath = Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeFileExtension);
            // No layer has it: what a mount that is not a layer of `config` resolves to, and the usual "does not exist"
            return ReadNodeFile(found.xml.Empty() ? fs.ResolvePath(virtualPath) : found.xml, out, error, virtualPath);
        };
    }

    std::expected<Path, String> FindEditableNodeFile(const FileSystem& fs, StringView ref) {
        if (!IsValidNodeRef(ref)) {
            return std::unexpected(String("not a valid reference"));
        }
        NodeFileInLayer found = FindInLayers(fs, ref);
        if (!found.xml.Empty() && !found.binary.Empty()) {
            return std::unexpected(BothFormsReason(found));
        }
        if (!found.binary.Empty()) {
            return std::unexpected(Format("'{}' is a cooked node file, which is read only", found.binary.View()));
        }
        if (found.xml.Empty()) {
            found.xml = fs.ResolvePath(Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeFileExtension));
        }
        if (found.xml.Empty()) {
            return std::unexpected(String("the node file does not exist"));
        }
        return eastl::move(found.xml);
    }

    std::expected<void, String> CheckNodeFileRoot(pugi::xml_node root, StringView versionLabel) {
        if (StringView{root.name()} != kNodeElementName) {
            return std::unexpected(Format("the document element of the node file is '{}', not '{}'", root.name(), kNodeElementName));
        }
        if (root.attribute(kNodeRefAttribute.data())) {
            return std::unexpected(String("the node of a node file cannot be a reference itself"));
        }
        if (!versionLabel.empty()) {
            return CheckContentVersion(root, versionLabel);
        }
        return {};
    }

    NodeExpansion LoadSceneDocument(const Path& sceneConfigFile, pugi::xml_document& out) {
        NodeExpansion result;
        out.reset();
        const Optional<FileInfo> info = GetFileInfo(sceneConfigFile);
        if (!info) {
            result.errors.push_back(Format("scene file '{}' does not exist", sceneConfigFile.View()));
            return result;
        }
        if (info->kind != FileKind::File) {
            result.errors.push_back(Format("scene file '{}' cannot be read: it is not a regular file", sceneConfigFile.View()));
            return result;
        }
        // load_file(const char*) is the ANSI code page on Windows, which a UTF-8 path is not
        const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(sceneConfigFile);
        if (!bytes) {
            result.errors.push_back(Format("scene file '{}' cannot be read: {}", sceneConfigFile.View(), bytes.error()));
            return result;
        }
        const pugi::xml_parse_result parsed = out.load_buffer(bytes->data(), bytes->size(), pugi::parse_default, pugi::encoding_auto);
        if (!parsed) {
            out.reset();
            result.errors.push_back(Format("scene file '{}' does not parse: {}", sceneConfigFile.View(), parsed.description()));
            return result;
        }
        return ExpandNodeReferences(out.document_element(), MakeDirectoryNodeLoader(sceneConfigFile.Parent()));
    }

}  // namespace BECore
