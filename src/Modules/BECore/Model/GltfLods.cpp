#include "GltfLods.h"

#include <BECore/Model/GltfJson.h>

namespace BECore {

    namespace {

        constexpr StringView kCoverageKey = "MSFT_screencoverage";

        /// What the file says of one node with levels, before it is known which nodes are levels
        struct NodeLevels {
            uint32_t source = 0;  ///< the node's index in the file
            Vector<uint32_t> levels;
            Optional<Vector<float>> screenSizes;
        };

        /// `extras` of a node is whatever an application put there, so only the list itself is held to a kind
        std::expected<Optional<Vector<float>>, String> ReadCoverage(JsonView node) {
            const Optional<JsonView> extras = node.Find("extras");
            if (!extras || !extras->IsObject()) {
                return Optional<Vector<float>>{};
            }
            const Optional<JsonView> coverage = extras->Find(kCoverageKey);
            if (!coverage) {
                return Optional<Vector<float>>{};
            }
            if (!coverage->IsArray()) {
                return std::unexpected(Format("'{}' is not an array", kCoverageKey));
            }
            Vector<float> sizes(coverage->Size());
            if (const auto read = GltfJson::FindFloats(*extras, kCoverageKey, sizes); !read) {
                return std::unexpected(read.error());
            }
            return Optional<Vector<float>>{std::move(sizes)};
        }

        /// The levels `MSFT_lod` of @p node names, as indices of the file; empty when the node has none
        std::expected<NodeLevels, String> ReadNodeLevels(JsonView node, uint32_t source, size_t nodeCount) {
            NodeLevels result;
            result.source = source;
            const auto extensions = GltfJson::FindObject(node, "extensions");
            if (!extensions) {
                return std::unexpected(extensions.error());
            }
            if (!*extensions) {
                return result;
            }
            const auto lod = GltfJson::FindObject(**extensions, kGltfLodExtension);
            if (!lod) {
                return std::unexpected(lod.error());
            }
            if (!*lod) {
                return result;
            }
            auto ids = GltfJson::ReadIndexList(**lod, "ids", nodeCount);
            if (!ids) {
                return std::unexpected(ids.error());
            }
            if (ids->empty()) {
                return result;
            }
            for (const uint32_t id : *ids) {
                if (id == source) {
                    return std::unexpected(String("it lists itself as a level of detail"));
                }
            }
            auto coverage = ReadCoverage(node);
            if (!coverage) {
                return std::unexpected(coverage.error());
            }
            result.levels = std::move(*ids);
            result.screenSizes = std::move(*coverage);
            return result;
        }

        Mat4 LocalOf(const ModelNode& node) {
            return node.matrix ? *node.matrix : node.rest.ToMat4();
        }

        /// The screen sizes of @p count levels besides level 0: the file's when they can be used, else the defaults
        Vector<float> ScreenSizesOf(Optional<Vector<float>>& given, size_t count, ModelData& model) {
            if (given) {
                bool usable = given->size() == count + 1;
                for (size_t i = 1; usable && i < given->size(); ++i) {
                    usable = (*given)[i] <= (*given)[i - 1];
                }
                if (usable) {
                    return std::move(*given);
                }
                model.AddWarning("MSFT_screencoverage needs one value per level, none above the one before it: the defaults are used");
            }
            Vector<float> sizes;
            sizes.reserve(count + 1);
            float size = kDefaultLodScreenSize;
            for (size_t i = 0; i < count; ++i) {
                sizes.push_back(size);
                size *= kDefaultLodScreenSizeRatio;
            }
            sizes.push_back(0.0f);
            return sizes;
        }

        void WarnOfMaterialLevels(const Vector<JsonView>& materials, ModelData& model) {
            for (const JsonView material : materials) {
                const Optional<JsonView> extensions = material.Find("extensions");
                if (extensions && extensions->IsObject() && extensions->Find(kGltfLodExtension)) {
                    model.AddWarning("MSFT_lod on a material is not read");
                    return;
                }
            }
        }

    }  // namespace

    std::expected<void, String> ImportGltfLods(JsonView document, Span<const uint32_t> nodeOfFile, ModelData& model) {
        const auto nodes = GltfJson::ReadObjects(document, "nodes");
        const auto materials = GltfJson::ReadObjects(document, "materials");
        for (const auto* list : {&nodes, &materials}) {
            if (!*list) {
                return std::unexpected(list->error());
            }
        }
        WarnOfMaterialLevels(*materials, model);

        Vector<NodeLevels> found;
        for (size_t i = 0; i < nodes->size(); ++i) {
            auto levels = ReadNodeLevels((*nodes)[i], static_cast<uint32_t>(i), nodeOfFile.size());
            if (!levels) {
                return std::unexpected(Format("node {}: {}", i, levels.error()));
            }
            if (!levels->levels.empty()) {
                for (uint32_t& level : levels->levels) {
                    level = nodeOfFile[level];
                    model.nodes[level].isLowerLevel = true;
                }
                found.push_back(std::move(*levels));
            }
        }
        if (found.empty()) {
            return {};
        }

        // A parent comes before its children, so one pass reaches the whole subtree of a level
        Vector<uint8_t> hasChildren(model.nodes.size(), 0);
        for (ModelNode& node : model.nodes) {
            if (node.parent) {
                hasChildren[*node.parent] = 1;
                node.isLowerLevel = node.isLowerLevel || model.nodes[*node.parent].isLowerLevel;
            }
        }

        for (NodeLevels& entry : found) {
            ModelNode& node = model.nodes[nodeOfFile[entry.source]];
            // This also refuses a node that lists one of its ancestors: the node is below a level then
            if (node.isLowerLevel) {
                return std::unexpected(Format("node {}: it has levels of detail and is itself a level, or below one", entry.source));
            }
            if (!node.mesh) {
                model.AddWarning("levels of detail of a node without a mesh are not shown");
                continue;
            }
            for (const uint32_t level : entry.levels) {
                if (hasChildren[level] != 0 || LocalOf(model.nodes[level]) != LocalOf(node)) {
                    model.AddWarning("of a level of detail only the mesh and the skin are used, not its children or its own transform");
                    break;
                }
            }
            node.lod = static_cast<uint32_t>(model.lods.size());
            ModelLod& lod = model.lods.emplace_back();
            lod.screenSizes = ScreenSizesOf(entry.screenSizes, entry.levels.size(), model);
            lod.levels = std::move(entry.levels);
        }
        return {};
    }

}  // namespace BECore
