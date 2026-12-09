#include "NodeFileEdits.h"

#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/NodeFileWrites.h>
#include <BECore/Scene/SceneNode.h>
#include <Widgets/AssetInspector/NodeFileView.h>

namespace BECore {

    namespace {

        struct Target {
            ContentAddress address;
            Vector<ContentWrite> writes;
        };

    }  // namespace

    namespace NodeFileEdits {

        std::expected<void, String> Apply(NodeFileDocument& document, const NodeFileView& view) {
            const SceneNode* const edited = view.GetSelected();
            const SceneNode* const reference = view.GetSelectedReference();
            if (edited == nullptr || reference == nullptr) {
                return {};
            }
            const auto& editedComponents = edited->GetComponents();
            const auto& referenceComponents = reference->GetComponents();
            if (editedComponents.size() != referenceComponents.size()) {
                return std::unexpected(String("the components of the node were added or removed, which a node file window does not edit"));
            }
            Vector<Target> targets;
            if (Vector<ContentWrite> writes = NodeFileWrites::CollectNodeWrites(*reference, *edited); !writes.empty()) {
                targets.push_back({NodeFileView::AddressOf(*edited), std::move(writes)});
            }
            for (size_t i = 0; i < editedComponents.size(); ++i) {
                auto writes = NodeFileWrites::CollectWrites(*referenceComponents[i], *editedComponents[i]);
                if (!writes) {
                    return std::unexpected(std::move(writes.error()));
                }
                if (!writes->empty()) {
                    targets.push_back({NodeFileView::AddressOf(*edited, editedComponents[i].Get()), std::move(*writes)});
                }
            }
            for (const Target& target : targets) {
                if (const auto written = document.SetMany(target.address, Span<const ContentWrite>(target.writes.data(), target.writes.size())); !written) {
                    return std::unexpected(written.error().message);
                }
            }
            return {};
        }

    }  // namespace NodeFileEdits

}  // namespace BECore
