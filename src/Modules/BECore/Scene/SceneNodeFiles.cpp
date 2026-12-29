#include "SceneNodeFiles.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/Config/XmlLineIndex.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/ReaderLimits.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Utils/AsciiText.h>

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
            if (const StringView field = FindFieldInBothSpellings(source, kComponentTypeAttribute); !field.empty()) {
                return Format("component '{}': field '{}' is written both as an attribute and as an element", type, field);
            }
            return {};
        }

        /// Puts @p prefix in front of the messages of @p messages from @p first on
        void Prefix(Vector<String>& messages, size_t first, StringView prefix) {
            for (size_t i = first; i < messages.size(); ++i) {
                messages[i] = Format("{}: {}", prefix, messages[i]);
            }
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
                if (child.type() != pugi::node_element || IsNodePatchElement(child)) {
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
            if (!CheckNodePatches(reference, error)) {
                return false;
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
                if (String reason; !CheckNodePatches(source, reason)) {
                    error = Format("component '{}': {}", type, reason);
                    return false;
                }
                overrides.push_back({source, target});
            }
            return true;
        }

        /// Writes what CollectOverrides accepted. @p placed gets what a patch of the node puts where a node stands, @p skippedWrites what ApplyNodePatches gives it
        void ApplyCollected(pugi::xml_node node, pugi::xml_node reference, const Vector<ComponentOverride>& overrides, Vector<String>& warnings, Vector<String>& skippedWrites,
                            FunctionRef<void(pugi::xml_node)> placed) {
            for (const StringView name : kNodeOverrideAttributes) {
                if (const pugi::xml_attribute attr = reference.attribute(name.data())) {
                    SetXmlAttribute(node, name.data(), attr.value());
                }
            }
            for (const ComponentOverride& item : overrides) {
                MergeOverrideFields(item.target, item.source, kComponentTypeAttribute);
                const size_t known = warnings.size();
                const size_t knownSkipped = skippedWrites.size();
                ApplyNodePatches(item.target, item.source, warnings, [](pugi::xml_node) {}, &skippedWrites);
                if (warnings.size() != known) {
                    const String label = Format("component '{}'", item.source.attribute(kComponentTypeAttribute.data()).as_string());
                    Prefix(warnings, known, label);
                    Prefix(skippedWrites, knownSkipped, label);
                }
            }
            ApplyNodePatches(node, reference, warnings, placed, &skippedWrites);
        }

        /// The line of the first element of @p document past the depth limit (0 when @p parsed gives no lines), or -1 when there is none.
        /// Asked right after the parse, before anything edits the document: pugixml removes a subtree recursively
        int32_t LineOfTooDeepElement(const pugi::xml_document& document, Span<const uint8_t> bytes, const pugi::xml_parse_result& parsed) {
            const pugi::xml_node tooDeep = FindTooDeepElement(document);
            if (!tooDeep) {
                return -1;
            }
            // The offsets of a text of another encoding are those of its conversion
            if (parsed.encoding != pugi::encoding_utf8) {
                return 0;
            }
            return XmlLineIndex(StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size())).LineOf(tooDeep);
        }

        /// The depth of @p node, the document element being 1
        size_t ElementDepth(pugi::xml_node node) {
            size_t depth = 0;
            for (; node.type() == pugi::node_element; node = node.parent()) {
                ++depth;
            }
            return depth;
        }

        /// Parses @p file into @p out and checks that its document element is a node that is not a reference itself and, when
        /// @p versionLabel is not empty, that its content version is the engine's (the label names the file in the message)
        bool ReadNodeFile(const Path& file, pugi::xml_document& out, String& error, StringView versionLabel = {}) {
            const Optional<FileInfo> info = file.Empty() ? Optional<FileInfo>{} : GetFileInfo(file);
            if (!info || info->kind != FileKind::File) {
                error = info ? "the node file cannot be read: it is not a regular file" : "the node file does not exist";
                return false;
            }
            if (info->size > ReaderLimits::kMaxXmlDocumentBytes) {
                error = Format("{}'{}' is {} bytes, over the {} of an XML document", kNodeFileLimitError, file.View(), info->size, ReaderLimits::kMaxXmlDocumentBytes);
                return false;
            }
            // load_file(const char*) is the ANSI code page on Windows, which a UTF-8 path is not
            const ScratchScope scratch;
            const auto read = ReadFileBytesScratch(file, scratch.GetArena(), ReaderLimits::kMaxScratchXmlBytes, ReaderLimits::kMaxXmlDocumentBytes);
            if (!read) {
                error = Format("the node file does not parse: {}", read.error());
                return false;
            }
            const Span<const uint8_t> bytes = read->Bytes();
            const pugi::xml_parse_result parsed = out.load_buffer(bytes.data(), bytes.size(), pugi::parse_default, pugi::encoding_auto);
            if (!parsed) {
                error = Format("the node file does not parse: {}", parsed.description());
                return false;
            }
            if (const int32_t line = LineOfTooDeepElement(out, bytes, parsed); line >= 0) {
                out.reset();
                error = Format("{}'{}', line {} is nested deeper than {} elements", kNodeFileLimitError, file.View(), line, ReaderLimits::kMaxXmlNesting);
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
            const bool loaded = reader.LoadFromFile(file);
            const IntrusivePtr<SceneNode> node = ReadCookedNode(reader, loaded, label, error);
            if (!node) {
                return false;
            }
            out.reset();
            AppendNodeElement(out, *node, NodeWriteOptions{.keepUnsavedFields = true, .keepSourceRefs = true});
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

        /// Where an expansion puts what it meets below the references it was asked for. The two lists of warnings may be one
        struct NestedSinks {
            Vector<String>& errors;                         // one per nested reference that was dropped
            Vector<String>& textWarnings;                   // of patches written where the expansion was asked to look
            Vector<String>& fileWarnings;                   // of patches written in the node files it opened
            Vector<String>* textSkippedWrites = nullptr;    // NestedNodeFindings::skippedWrites of the nested references of the text
            Vector<UnloadedReference>* unloaded = nullptr;  // the dropped nested references, those of node files too
        };

        /// The one implementation of a reference, for one call: the files it read, the ones it has open and what it took up
        class NodeExpander {
        public:
            NodeExpander(bool markSource, NodeFileChain chain, NestedSinks sinks) : _sinks(sinks), _textDepth(chain.size()), _markSource(markSource) {
                _chain.assign(chain.begin(), chain.end());
            }

            /**
             * @brief Puts a copy of the file's `<node>` into @p parent (before @p before, at the end when that is empty), expands
             * what is below it and applies the overrides. On false nothing of it is left in @p parent. The copy goes straight
             * into the document that keeps it: a `xml_document` of its own per reference would cost a page
             *
             * @param warnings Of the patches written in @p reference itself
             * @param skippedWrites Those of them that say a write was skipped
             */
            bool Insert(pugi::xml_node reference, NodeFileLoaderRef loader, pugi::xml_node parent, pugi::xml_node before, String& error, Vector<String>& warnings, Vector<String>& skippedWrites) {
                const char* ref = reference.attribute(kNodeRefAttribute.data()).as_string();
                if (!IsValidNodeRef(ref)) {
                    error = "not a valid reference (segments of letters, digits, '_' and '-' separated by '/')";
                    return false;
                }
                if (const auto open = eastl::find(_chain.begin(), _chain.end(), StringView{ref}); open != _chain.end()) {
                    String files;
                    for (auto file = open; file != _chain.end(); ++file) {
                        files.append(Format("{} -> ", *file));
                    }
                    error = Format("the reference closes a cycle: {}{}", files, ref);
                    return false;
                }
                if (_chain.size() >= kMaxNodeNestingDepth) {
                    error = Format("the reference is nested deeper than {} node files", kMaxNodeNestingDepth);
                    ++_cuts;
                    return false;
                }

                const CachedNodeFile& file = LoadCached(_cache, ref, loader);
                if (!file.error.empty()) {
                    error = file.error;
                    _cuts += StringView(error).starts_with(kNodeFileLimitError) ? 1 : 0;
                    return false;
                }

                const pugi::xml_node source = file.document.document_element();
                pugi::xml_node node = before ? parent.insert_copy_before(source, before) : parent.append_copy(source);
                // The version is a fact about the file, not about the node in the live scene
                node.remove_attribute(kContentVersionAttribute.data());
                Vector<ComponentOverride> overrides;
                if (!CollectOverrides(node, reference, overrides, error)) {
                    RemoveSubtree(node);
                    return false;
                }
                // The file's own references come first, so the overrides of this one find their nodes
                _chain.push_back(ref);
                ExpandChildren(node, loader);
                _chain.pop_back();
                ApplyCollected(node, reference, overrides, warnings, skippedWrites, [this, loader](pugi::xml_node placed) { ExpandNode(placed, loader); });
                // The copy stands below what holds it and patches add to it, so the whole can be deeper than each file
                CutToLimit(node, "node file", ref, _sinks.errors);
                if (_markSource) {
                    SetXmlAttribute(node, kNodeSourceAttribute.data(), ref);
                }
                return true;
            }

            /**
             * @brief Removes what stands past the depth limit below @p node, with one error in @p errors that names the node it was in
             * and, when @p name is not empty, the @p kind of thing named @p name (a scene, a node file)
             */
            void CutToLimit(pugi::xml_node node, StringView kind, StringView name, Vector<String>& errors) {
                const size_t depth = ElementDepth(node);
                const size_t maxBelow = depth < ReaderLimits::kMaxXmlNesting ? ReaderLimits::kMaxXmlNesting - depth + 1 : 1;
                pugi::xml_node cut = RemoveTooDeepElements(node, maxBelow);
                if (!cut) {
                    return;
                }
                while (cut.type() == pugi::node_element && StringView{cut.name()} != kNodeElementName) {
                    cut = cut.parent();
                }
                const String where = name.empty() ? String() : Format("{} '{}', ", kind, name);
                errors.push_back(Format("{}node '{}': what is nested deeper than {} elements is dropped", where, cut.attribute(kSceneNameAttribute.data()).value(), ReaderLimits::kMaxXmlNesting));
                ++_cuts;
            }

            /// How often something was dropped for a limit
            size_t Cuts() const {
                return _cuts;
            }

            /// Expands what is a reference in the `<children>` of @p node, at any depth
            void ExpandChildren(pugi::xml_node node, NodeFileLoaderRef loader) {
                VisitChildNodes(node, [this, loader](pugi::xml_node child) { ExpandNode(child, loader); });
            }

            /// How many references written where the expansion was asked to look were replaced below the nodes it was given
            size_t ExpandedInText() const {
                return _expandedInText;
            }

        private:
            /// @p node stands where a node does, below what the expansion was asked for: replaces it when it is a reference
            void ExpandNode(pugi::xml_node node, NodeFileLoaderRef loader) {
                // Left for the cut: going on would recurse as deep as the files compose
                if (ElementDepth(node) > ReaderLimits::kMaxXmlNesting) {
                    return;
                }
                const pugi::xml_attribute refAttribute = node.attribute(kNodeRefAttribute.data());
                if (!refAttribute) {
                    ExpandChildren(node, loader);
                    return;
                }

                const bool inText = _chain.size() == _textDepth;
                const auto label = [this, inText, &refAttribute] {
                    return inText ? Format("nested reference '{}'", refAttribute.as_string()) : Format("nested reference '{}' in node file '{}'", refAttribute.as_string(), _chain.back());
                };
                pugi::xml_node parent = node.parent();
                String error;
                Vector<String> warnings;
                Vector<String> skippedWrites;
                bool inserted = false;
                const size_t knownCuts = _cuts;
                // What a text nests is as long as the text; what node files bring can multiply
                if (!_chain.empty() && ++_takenFromFiles > kMaxNestedNodeReferences) {
                    error = Format("more than {} references nested in node files in one expansion", kMaxNestedNodeReferences);
                    ++_cuts;
                } else {
                    inserted = Insert(node, loader, parent, node, error, warnings, skippedWrites);
                }
                if (inserted) {
                    _expandedInText += inText ? 1 : 0;
                    for (const String& warning : warnings) {
                        (inText ? _sinks.textWarnings : _sinks.fileWarnings).push_back(Format("{}: {}", label(), warning));
                    }
                    if (inText && _sinks.textSkippedWrites != nullptr) {
                        for (const String& warning : skippedWrites) {
                            _sinks.textSkippedWrites->push_back(Format("{}: {}", label(), warning));
                        }
                    }
                } else {
                    _sinks.errors.push_back(Format("{}: {}", label(), error));
                    // What a limit cuts from node files refuses a save anyway, and there may be any number of them
                    if (_sinks.unloaded != nullptr && (inText || _cuts == knownCuts)) {
                        UnloadedReference& dropped = _sinks.unloaded->emplace_back();
                        dropped.ref = refAttribute.as_string();
                        dropped.reason = eastl::move(error);
                        dropped.element = XmlFieldDiff::CompactText(node);
                        dropped.chain.assign(_chain.begin(), _chain.end());
                        dropped.inText = inText;
                        // A reference of the text gets here only by a patch: ExpandSceneNode walks those written without one
                        dropped.patched = inText;
                    }
                }
                RemoveSubtree(node);
            }

            NodeFileCache _cache;
            NestedSinks _sinks;
            SmallVector<StringView, kMaxNodeNestingDepth> _chain;  // views of the attributes of the references being replaced
            size_t _textDepth = 0;
            size_t _takenFromFiles = 0;
            size_t _expandedInText = 0;
            size_t _cuts = 0;
            bool _markSource = false;
        };

        /// What an expansion puts in front of a message about the reference @p ref of the scene @p scene
        String ReferenceLabel(StringView scene, StringView ref) {
            return Format("scene '{}': node reference '{}'", scene, ref);
        }

        /// The node @p el of the text of the scene @p scene: replaced when it is a reference, else looked through for more
        void ExpandSceneNode(pugi::xml_node el, StringView scene, NodeExpander& expander, NodeFileLoaderRef loader, NodeExpansion& result) {
            // Left for the cut of the scene
            if (ElementDepth(el) > ReaderLimits::kMaxXmlNesting) {
                return;
            }
            const pugi::xml_attribute refAttr = el.attribute(kNodeRefAttribute.data());
            if (!refAttr) {
                VisitChildNodes(el, [&](pugi::xml_node child) { ExpandSceneNode(child, scene, expander, loader, result); });
                return;
            }

            pugi::xml_node parent = el.parent();
            String error;
            const size_t knownErrors = result.errors.size();
            const size_t knownWarnings = result.warnings.size();
            Vector<String> unheardSkipped;
            const bool inserted = expander.Insert(el, loader, parent, el, error, result.warnings, unheardSkipped);
            if (result.errors.size() != knownErrors || result.warnings.size() != knownWarnings) {
                const String label = ReferenceLabel(scene, refAttr.as_string());
                Prefix(result.errors, knownErrors, label);
                Prefix(result.warnings, knownWarnings, label);
            }
            if (inserted) {
                ++result.expanded;
            } else {
                result.errors.push_back(Format("{}: {}", ReferenceLabel(scene, refAttr.as_string()), error));
                UnloadedReference& dropped = result.unloaded.emplace_back();
                dropped.ref = refAttr.as_string();
                dropped.reason = eastl::move(error);
                dropped.element = XmlFieldDiff::CompactText(el);
                dropped.inText = true;
            }
            RemoveSubtree(el);
        }

        void ExpandScene(pugi::xml_node sceneEl, NodeExpander& expander, NodeFileLoaderRef loader, NodeExpansion& result) {
            const StringView sceneName = sceneEl.attribute(kSceneNameAttribute.data()).as_string();
            const size_t knownCuts = expander.Cuts();
            const size_t knownUnloaded = result.unloaded.size();

            for (pugi::xml_node nodesEl = sceneEl.child(kNodesElementName.data()); nodesEl; nodesEl = nodesEl.next_sibling(kNodesElementName.data())) {
                VisitListedNodes(nodesEl, [&](pugi::xml_node el) { ExpandSceneNode(el, sceneName, expander, loader, result); });
            }
            expander.CutToLimit(sceneEl, "scene", sceneName, result.errors);
            if (expander.Cuts() != knownCuts) {
                result.cutScenes.emplace_back(sceneName);
            }
            for (size_t i = knownUnloaded; i < result.unloaded.size(); ++i) {
                result.unloaded[i].scene = sceneName;
            }
        }

    }  // namespace

    bool SameItemIdentity(pugi::xml_node left, pugi::xml_node right, Span<const StringView> identity) {
        return eastl::all_of(identity.begin(), identity.end(), [&](StringView attribute) { return StringView{left.attribute(attribute.data()).value()} == right.attribute(attribute.data()).value(); });
    }

    void VisitListedNodes(pugi::xml_node list, FunctionRef<void(pugi::xml_node)> visit) {
        pugi::xml_node next;
        for (pugi::xml_node node = list.child(kNodeElementName.data()); node; node = next) {
            next = node.next_sibling(kNodeElementName.data());
            visit(node);
        }
    }

    void VisitChildNodes(pugi::xml_node node, FunctionRef<void(pugi::xml_node)> visit) {
        for (pugi::xml_node list = node.child(kChildrenElementName.data()); list; list = list.next_sibling(kChildrenElementName.data())) {
            VisitListedNodes(list, visit);
        }
    }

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

    StringView NodeRefOfPath(StringView path) {
        const size_t start = kNodeFilesMountPoint.size() + 1;
        if (!PathIsUnder(path, kNodeFilesMountPoint) || path.size() <= start + kNodeFileExtension.size() || !AsciiText::EndsWithIgnoreCase(path, kNodeFileExtension)) {
            return {};
        }
        return path.substr(start, path.size() - start - kNodeFileExtension.size());
    }

    bool ApplyNodeOverrides(pugi::xml_node node, pugi::xml_node reference, String& error, Vector<String>* warnings) {
        Vector<ComponentOverride> overrides;
        if (!CollectOverrides(node, reference, overrides, error)) {
            return false;
        }
        Vector<String> unheard;
        Vector<String> unheardSkipped;
        ApplyCollected(node, reference, overrides, warnings != nullptr ? *warnings : unheard, unheardSkipped, [](pugi::xml_node) {});
        return true;
    }

    bool ExpandNodeReference(pugi::xml_node reference, NodeFileLoaderRef loader, bool markSource, pugi::xml_document& out, String& error, Vector<String>* warnings, NestedNodeFindings* nested,
                             NodeFileChain chain) {
        out.reset();
        NestedNodeFindings unheardNested;
        Vector<String> unheard;
        NestedNodeFindings& below = nested != nullptr ? *nested : unheardNested;
        Vector<String>& own = warnings != nullptr ? *warnings : unheard;
        NodeExpander expander(markSource, chain, {below.errors, own, below.warnings, &below.skippedWrites, &below.unloaded});
        const bool inserted = expander.Insert(reference, loader, out, {}, error, own, below.skippedWrites);
        below.cutByLimit = below.cutByLimit || expander.Cuts() != 0;
        return inserted;
    }

    NodeExpansion ExpandChildReferences(pugi::xml_node node, NodeFileLoaderRef loader, NodeFileChain chain, bool markSource) {
        NodeExpansion result;
        NodeExpander expander(markSource, chain, {result.errors, result.warnings, result.warnings, nullptr, &result.unloaded});
        expander.ExpandChildren(node, loader);
        expander.CutToLimit(node, "node file", chain.empty() ? StringView{} : chain.back(), result.errors);
        result.cutByLimit = expander.Cuts() != 0;
        result.expanded = expander.ExpandedInText();
        return result;
    }

    NodeExpansion ExpandNodeReferences(pugi::xml_node configRoot, NodeFileLoaderRef loader, bool markSource) {
        NodeExpansion result;
        NodeExpander expander(markSource, {}, {result.errors, result.warnings, result.warnings, nullptr, &result.unloaded});
        for (pugi::xml_node scenesEl = configRoot.child(kScenesElement.data()); scenesEl; scenesEl = scenesEl.next_sibling(kScenesElement.data())) {
            for (pugi::xml_node sceneEl = scenesEl.child(kSceneElement.data()); sceneEl; sceneEl = sceneEl.next_sibling(kSceneElement.data())) {
                ExpandScene(sceneEl, expander, loader, result);
            }
        }
        // Those a patch written in the scene brought
        result.expanded += expander.ExpandedInText();
        result.cutByLimit = expander.Cuts() != 0;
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
            const std::expected<NodeFileLocation, String> found = FindNodeFile(fs, ref);
            if (!found) {
                error = found.error();
                return false;
            }
            if (found->cooked) {
                return ReadNodeFileBinary(found->file, Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeBinaryExtension), out, error);
            }
            return ReadNodeFile(found->file, out, error, Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeFileExtension));
        };
    }

    std::expected<NodeFileLocation, String> FindNodeFile(const FileSystem& fs, StringView ref) {
        if (!IsValidNodeRef(ref)) {
            return std::unexpected(String("not a valid reference"));
        }
        NodeFileInLayer found = FindInLayers(fs, ref);
        if (!found.xml.Empty() && !found.binary.Empty()) {
            return std::unexpected(BothFormsReason(found));
        }
        if (!found.binary.Empty()) {
            return NodeFileLocation{eastl::move(found.binary), true};
        }
        // No layer has it: what a mount that is not a layer of `config` resolves to, and the usual "does not exist"
        if (found.xml.Empty()) {
            found.xml = fs.ResolvePath(Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeFileExtension));
        }
        return NodeFileLocation{eastl::move(found.xml), false};
    }

    NodeFileLoader MakeFailingNodeLoader(StringView reason) {
        return [reason = String(reason)](StringView, pugi::xml_document&, String& error) {
            error = reason;
            return false;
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
        if (info->size > ReaderLimits::kMaxXmlDocumentBytes) {
            result.errors.push_back(Format("scene file '{}' is {} bytes, over the {} of an XML document", sceneConfigFile.View(), info->size, ReaderLimits::kMaxXmlDocumentBytes));
            result.cutByLimit = true;
            return result;
        }
        // load_file(const char*) is the ANSI code page on Windows, which a UTF-8 path is not
        {
            const ScratchScope scratch;
            const auto read = ReadFileBytesScratch(sceneConfigFile, scratch.GetArena(), ReaderLimits::kMaxScratchXmlBytes, ReaderLimits::kMaxXmlDocumentBytes);
            if (!read) {
                result.errors.push_back(Format("scene file '{}' cannot be read: {}", sceneConfigFile.View(), read.error()));
                return result;
            }
            const Span<const uint8_t> bytes = read->Bytes();
            const pugi::xml_parse_result parsed = out.load_buffer(bytes.data(), bytes.size(), pugi::parse_default, pugi::encoding_auto);
            if (!parsed) {
                out.reset();
                result.errors.push_back(Format("scene file '{}' does not parse: {}", sceneConfigFile.View(), parsed.description()));
                return result;
            }
            if (const int32_t line = LineOfTooDeepElement(out, bytes, parsed); line >= 0) {
                out.reset();
                result.errors.push_back(Format("scene file '{}', line {} is nested deeper than {} elements", sceneConfigFile.View(), line, ReaderLimits::kMaxXmlNesting));
                result.cutByLimit = true;
                return result;
            }
        }
        return ExpandNodeReferences(out.document_element(), MakeDirectoryNodeLoader(sceneConfigFile.Parent()));
    }

}  // namespace BECore
