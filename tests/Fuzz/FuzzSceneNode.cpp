#include <BECore/Config/ConfigManager.h>
#include <BECore/Config/XmlDepth.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        /// The references the node files of the input are found under
        constexpr StringView kNodeRef = "nodes/Fuzz";
        constexpr StringView kInnerRef = "nodes/Inner";

        /// The scene an input without a NUL byte is a node file for: one reference, no override
        constexpr const char* kReferenceScene = R"(<SceneManager><scenes><scene type="Scene" name="Fuzz"><nodes><node ref="nodes/Fuzz"/></nodes></scene></scenes></SceneManager>)";

        /// What stands in @p text before its first NUL byte; @p text is left with what follows it, empty when there is none
        StringView TakePart(StringView& text) {
            const size_t separator = text.find('\0');
            const StringView part = text.substr(0, separator);
            text = separator == StringView::npos ? StringView{} : text.substr(separator + 1);
            return part;
        }

        /// Whether @p document is a node file the loader accepts: parses, and its document element is a `node` that is no reference
        bool IsNodeFile(const pugi::xml_document& document) {
            const pugi::xml_node root = document.document_element();
            return root && StringView(root.name()) == kNodeElementName && !root.attribute(kNodeRefAttribute.data());
        }

        /// Takes the marks of the sources out of @p element and what is below, so that those left after an expansion are its own
        void RemoveSourceMarks(pugi::xml_node element) {
            element.remove_attribute(kNodeSourceAttribute.data());
            for (const pugi::xml_node child : element.children()) {
                RemoveSourceMarks(child);
            }
        }

        /// A loader that serves the node files of the input and nothing else, and counts what it is asked for them
        struct InputFiles {
            String node;
            String inner;
            size_t nodeReads = 0;
            size_t innerReads = 0;

            bool operator()(StringView ref, pugi::xml_document& out, String& error) {
                if (ref != kNodeRef && ref != kInnerRef) {
                    error = "no such node file";
                    return false;
                }
                const String& text = ref == kNodeRef ? node : inner;
                ++(ref == kNodeRef ? nodeReads : innerReads);
                if (!out.load_buffer(text.data(), text.size()) || !IsNodeFile(out)) {
                    error = "not a node file";
                    return false;
                }
                // As the readers of the engine refuse it, before anything edits the document
                if (FindTooDeepElement(out)) {
                    error = Format("{}nested too deep", kNodeFileLimitError);
                    return false;
                }
                RemoveSourceMarks(out.document_element());
                return true;
            }
        };

        /// The places of nodes the expansion looks at: how many hold a reference, how many an instance with its mark
        struct NodeCounts {
            size_t references = 0;
            size_t instances = 0;

            /// @p node stands where a node does; what is below a reference is its overrides
            void Add(pugi::xml_node node) {
                instances += node.attribute(kNodeSourceAttribute.data()) ? 1 : 0;
                if (node.attribute(kNodeRefAttribute.data())) {
                    ++references;
                    return;
                }
                AddBelow(node);
            }

            void AddBelow(pugi::xml_node node) {
                for (const pugi::xml_node list : node.children(kChildrenElementName.data())) {
                    for (const pugi::xml_node child : list.children(kNodeElementName.data())) {
                        Add(child);
                    }
                }
            }
        };

        /// The counts over every `nodes` of every `scene` of every `scenes` of the root
        NodeCounts CountNodes(pugi::xml_node root) {
            NodeCounts counts;
            for (const pugi::xml_node scenes : root.children("scenes")) {
                for (const pugi::xml_node scene : scenes.children("scene")) {
                    for (const pugi::xml_node nodes : scene.children(kNodesElementName.data())) {
                        for (const pugi::xml_node node : nodes.children(kNodeElementName.data())) {
                            counts.Add(node);
                        }
                    }
                }
            }
            return counts;
        }

        /// The content of the node file of the input expanded as its document and the cook do, the file itself in the chain
        void CheckNodeFileContent(InputFiles& files) {
            pugi::xml_document file;
            if (!file.load_buffer(files.node.data(), files.node.size()) || !IsNodeFile(file) || FindTooDeepElement(file)) {
                return;
            }
            const StringView chain[] = {kNodeRef};
            ExpandChildReferences(file.document_element(), files, chain);
            NodeCounts counts;
            counts.AddBelow(file.document_element());
            FUZZ_CHECK(counts.references == 0);
            const NodeExpansion again = ExpandChildReferences(file.document_element(), files, chain);
            FUZZ_CHECK(again.expanded == 0 && again.errors.empty());
        }

    }  // namespace

    void FuzzSceneNode(const uint8_t* data, size_t size) {
        StringView rest(reinterpret_cast<const char*>(data), size);
        // Each text in a buffer of its own, as the loaders have it (a file is read into one): pugixml reads a text that looks like UTF-16 or UTF-32 as words
        String sceneText(kReferenceScene);
        InputFiles files;
        if (rest.find('\0') == StringView::npos) {
            files.node = String(rest);
        } else {
            sceneText = String(TakePart(rest));
            files.node = String(TakePart(rest));
            files.inner = String(rest);
        }

        pugi::xml_document sceneDocument;
        if (!sceneDocument.load_buffer(sceneText.data(), sceneText.size()) || !sceneDocument.document_element() || FindTooDeepElement(sceneDocument)) {
            return;
        }

        // The expansion alone is pure pugixml: every reference is replaced or reported, what is left has none where a node stands, each file was read once
        // and the instances are those the text can write and the limit lets the files add
        pugi::xml_document expanded;
        RemoveSourceMarks(expanded.append_copy(sceneDocument.document_element()));
        const size_t references = CountNodes(expanded.document_element()).references;
        const NodeExpansion expansion = ExpandNodeReferences(expanded.document_element(), files, true);
        const NodeCounts counts = CountNodes(expanded.document_element());
        // A cut takes references out with one error for all of them
        FUZZ_CHECK(expansion.cutByLimit || expansion.expanded + expansion.errors.size() >= references);
        FUZZ_CHECK(!FindTooDeepElement(expanded));
        FUZZ_CHECK(counts.references == 0);
        FUZZ_CHECK(counts.instances <= sceneText.size() + kMaxNestedNodeReferences);
        FUZZ_CHECK(files.nodeReads <= 1 && files.innerReads <= 1);
        const NodeExpansion again = ExpandNodeReferences(expanded.document_element(), files, true);
        FUZZ_CHECK(again.expanded == 0 && again.errors.empty());

        CheckNodeFileContent(files);

        // A component that plays when it is attached (`AnimationPlayerComponent`) reads the clips it names from the game's config manager, which asserts
        // until it was initialized; with no config folder mounted that leaves it empty
        CoreManager::GetConfigManager().Initialize();

        // The components of the expanded scene deserialized, as the loader does
        const IntrusivePtr<SceneManager> manager = LoadSceneManager(XmlNode{sceneDocument.document_element()}, files);
        FUZZ_CHECK(manager);
    }

}  // namespace BECore::Fuzz
