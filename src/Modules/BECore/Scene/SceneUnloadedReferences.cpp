#include "SceneUnloadedReferences.h"

#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/Overrides/NodeOverridePatch.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        // A processing instruction of this name stands for a held element; its value is the index of the element
        constexpr const char* kPlaceholderName = "unloaded-reference";

        /// An element of the text to take out, with the records it stands for
        struct Target {
            pugi::xml_node element;
            Vector<const UnloadedReference*> references;
        };

        /// Finds the elements of the records in the text of a scene, walking where an expansion meets references
        class TextSearch {
        public:
            explicit TextSearch(Span<const UnloadedReference> references) {
                for (const UnloadedReference& reference : references) {
                    if (reference.inText) {
                        _wanted.push_back(&reference);
                    }
                }
            }

            /// Searches the node @p node of the text; @p patched when a patch brings it
            void Search(pugi::xml_node node, bool patched) {
                if (const UnloadedReference* reference = Claim(node, patched)) {
                    _targets.push_back({node, {reference}});
                    return;
                }
                VisitChildNodes(node, [this, patched](pugi::xml_node child) { Search(child, patched); });
                for (const pugi::xml_node patch : node.children()) {
                    if (IsNodePatchElement(patch)) {
                        SearchPatch(patch);
                    }
                }
            }

            const Vector<Target>& GetTargets() const {
                return _targets;
            }

        private:
            void SearchPatch(pugi::xml_node patch) {
                Target target{patch, {}};
                VisitListedNodes(patch, [this, &target](pugi::xml_node item) {
                    if (const UnloadedReference* reference = Claim(item, true)) {
                        target.references.push_back(reference);
                    }
                });
                // Nothing inside a patch that goes whole is a target of its own
                if (!target.references.empty()) {
                    _targets.push_back(eastl::move(target));
                    return;
                }
                VisitListedNodes(patch, [this](pugi::xml_node item) { Search(item, true); });
                VisitChildNodes(patch, [this](pugi::xml_node child) { Search(child, true); });
            }

            /// The record that @p node is the element of, taken off the ones still looked for: two identical references are two records
            const UnloadedReference* Claim(pugi::xml_node node, bool patched) {
                if (_wanted.empty() || !node.attribute(kNodeRefAttribute.data())) {
                    return nullptr;
                }
                const String text = XmlFieldDiff::CompactText(node);
                const auto found = eastl::find_if(_wanted.begin(), _wanted.end(), [&](const UnloadedReference* reference) { return reference->patched == patched && reference->element == text; });
                if (found == _wanted.end()) {
                    return nullptr;
                }
                const UnloadedReference* reference = *found;
                _wanted.erase(found);
                return reference;
            }

            Vector<const UnloadedReference*> _wanted;
            Vector<Target> _targets;
        };

    }  // namespace

    const UnloadedReference* FindReferenceThatLoadsNow(Span<const UnloadedReference> references, NodeFileLoaderRef loader) {
        // Instances of one file drop the same references, and each try reads the files
        HashSet<String> tried;
        for (const UnloadedReference& reference : references) {
            if (reference.inText) {
                continue;
            }
            String key = reference.element;
            SmallVector<StringView, kMaxNodeNestingDepth> chain;
            for (const String& file : reference.chain) {
                key.append("\n").append(file);
                chain.push_back(file);
            }
            if (!tried.insert(key).second) {
                continue;
            }
            pugi::xml_document element;
            pugi::xml_document expanded;
            String error;
            if (element.load_buffer(reference.element.data(), reference.element.size()) &&
                ExpandNodeReference(element.document_element(), loader, false, expanded, error, nullptr, nullptr, {chain.data(), chain.size()})) {
                return &reference;
            }
        }
        return nullptr;
    }

    const UnloadedReference* HeldReferences::GetFirst() const {
        return _held.empty() ? nullptr : _held.front().references.front();
    }

    void HeldReferences::TakeOut(pugi::xml_node sceneEl, Span<const UnloadedReference> references) {
        if (references.empty()) {
            return;
        }
        TextSearch search(references);
        for (pugi::xml_node nodesEl = sceneEl.child(kNodesElementName.data()); nodesEl; nodesEl = nodesEl.next_sibling(kNodesElementName.data())) {
            VisitListedNodes(nodesEl, [&search](pugi::xml_node node) { search.Search(node, false); });
        }
        for (const Target& target : search.GetTargets()) {
            pugi::xml_node parent = target.element.parent();
            pugi::xml_node placeholder = parent.insert_child_before(pugi::node_pi, target.element);
            placeholder.set_name(kPlaceholderName);
            placeholder.set_value(Format("{}", _held.size()).c_str());
            _held.push_back({_elements.append_copy(target.element), target.references});
            parent.remove_child(target.element);
        }
    }

    const UnloadedReference* HeldReferences::PutBack(pugi::xml_node sceneEl, Vector<SceneWriteNote>& notes) const {
        const UnloadedReference* lost = nullptr;
        for (size_t i = 0; i < _held.size(); ++i) {
            const String index = Format("{}", i);
            const pugi::xml_node placeholder =
                sceneEl.find_node([&index](pugi::xml_node node) { return node.type() == pugi::node_pi && StringView{node.name()} == kPlaceholderName && StringView{node.value()} == index; });
            // Gone with the element that held it
            if (!placeholder) {
                lost = _held[i].references.front();
                continue;
            }
            pugi::xml_node parent = placeholder.parent();
            parent.insert_copy_before(_held[i].element, placeholder);
            parent.remove_child(placeholder);
            for (const UnloadedReference* reference : _held[i].references) {
                notes.push_back({SceneWriteNoteKind::KeptReference, nullptr, Format("node reference '{}': kept as written, it did not load: {}", reference->ref, reference->reason)});
            }
        }
        return lost;
    }

}  // namespace BECore
