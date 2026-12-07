#include "GltfSkeleton.h"

#include <BECore/Model/GltfJson.h>

namespace BECore {

    namespace {

        /// A matrix as glTF writes one: its elements column by column
        Mat4 MatrixOfColumns(const float* m) {
            return Mat4::FromColumns({m[0], m[1], m[2], m[3]}, {m[4], m[5], m[6], m[7]}, {m[8], m[9], m[10], m[11]}, {m[12], m[13], m[14], m[15]});
        }

        std::expected<ModelNode, String> ReadNode(JsonView source, size_t meshCount, size_t skinCount) {
            ModelNode node;
            const auto name = GltfJson::ReadName(source);
            if (!name) {
                return std::unexpected(name.error());
            }
            node.name = *name;
            const auto mesh = GltfJson::FindIndex(source, "mesh", meshCount);
            const auto skin = GltfJson::FindIndex(source, "skin", skinCount);
            for (const auto* member : {&mesh, &skin}) {
                if (!*member) {
                    return std::unexpected(member->error());
                }
            }
            node.mesh = *mesh;
            node.skin = *skin;

            Array<float, Mat4::kElementCount> m{};
            const auto hasMatrix = GltfJson::FindFloats(source, "matrix", m);
            if (!hasMatrix) {
                return std::unexpected(hasMatrix.error());
            }
            if (*hasMatrix) {
                node.matrix = MatrixOfColumns(m.data());
                return node;
            }
            Array<float, 3> translation{};
            Array<float, 4> rotation{0.0f, 0.0f, 0.0f, 1.0f};
            Array<float, 3> scale{1.0f, 1.0f, 1.0f};
            const auto readTranslation = GltfJson::FindFloats(source, "translation", translation);
            const auto readRotation = GltfJson::FindFloats(source, "rotation", rotation);
            const auto readScale = GltfJson::FindFloats(source, "scale", scale);
            for (const auto* member : {&readTranslation, &readRotation, &readScale}) {
                if (!*member) {
                    return std::unexpected(member->error());
                }
            }
            node.rest.translation = {translation[0], translation[1], translation[2]};
            node.rest.rotation = UnitRotation({rotation[0], rotation[1], rotation[2], rotation[3]});
            node.rest.scale = {scale[0], scale[1], scale[2]};
            return node;
        }

        /// The node indices of the file, every parent before its children. @p parents (as many as @p sources, empty) gets each node's parent
        std::expected<Vector<uint32_t>, String> OrderNodes(const Vector<JsonView>& sources, Vector<Optional<uint32_t>>& parents) {
            Vector<Vector<uint32_t>> children(sources.size());
            for (size_t i = 0; i < sources.size(); ++i) {
                auto list = GltfJson::ReadIndexList(sources[i], "children", sources.size());
                if (!list) {
                    return std::unexpected(Format("node {}: {}", i, list.error()));
                }
                for (const uint32_t child : *list) {
                    if (parents[child]) {
                        return std::unexpected(Format("node {} has two parents", child));
                    }
                    parents[child] = static_cast<uint32_t>(i);
                }
                children[i] = std::move(*list);
            }

            // Breadth first from the roots, with no recursion: a file may chain any number of nodes
            Vector<uint32_t> order;
            order.reserve(sources.size());
            for (size_t i = 0; i < sources.size(); ++i) {
                if (!parents[i]) {
                    order.push_back(static_cast<uint32_t>(i));
                }
            }
            for (size_t next = 0; next < order.size(); ++next) {
                for (const uint32_t child : children[order[next]]) {
                    order.push_back(child);
                }
            }
            // With one parent at most, what no root reaches is a cycle or hangs from one
            if (order.size() != sources.size()) {
                return std::unexpected(String("the nodes form a cycle"));
            }
            return order;
        }

        std::expected<ModelSkin, String> ReadSkin(JsonView source, const GltfBuffers& buffers, Span<const uint32_t> nodeOfFile) {
            auto joints = GltfJson::ReadIndexList(source, "joints", nodeOfFile.size());
            if (!joints) {
                return std::unexpected(joints.error());
            }
            if (joints->empty()) {
                return std::unexpected(String("it has no joints"));
            }
            if (joints->size() > kMaxSkinJoints) {
                return std::unexpected(Format("it has {} joints, and at most {} are supported", joints->size(), kMaxSkinJoints));
            }
            ModelSkin skin;
            skin.joints = std::move(*joints);
            for (uint32_t& joint : skin.joints) {
                joint = nodeOfFile[joint];
            }
            skin.inverseBindMatrices.resize(skin.joints.size());

            const auto index = GltfJson::FindUint(source, "inverseBindMatrices");
            if (!index) {
                return std::unexpected(index.error());
            }
            if (!*index) {
                return skin;
            }
            const auto accessor = buffers.Open(**index);
            if (!accessor) {
                return std::unexpected(accessor.error());
            }
            if (accessor->elementType != GltfElementType::Mat4 || accessor->componentType != GltfComponentType::Float32) {
                return std::unexpected(String("inverse bind matrices are 4x4 matrices of floats"));
            }
            if (accessor->count != skin.joints.size()) {
                return std::unexpected(Format("{} inverse bind matrices for {} joints", accessor->count, skin.joints.size()));
            }
            Vector<float> values;
            if (const auto read = accessor->ReadFloats(values); !read) {
                return std::unexpected(read.error());
            }
            for (size_t i = 0; i < skin.joints.size(); ++i) {
                skin.inverseBindMatrices[i] = MatrixOfColumns(values.data() + i * Mat4::kElementCount);
            }
            return skin;
        }

        /// The influences were read before it was known which skin moves them: a node is where a mesh and a skin meet
        std::expected<void, String> CheckInfluences(const ModelData& model, Span<const uint32_t> nodeOfFile) {
            // Once per mesh, not per node: any number of nodes may share one
            Vector<uint8_t> highestJoint(model.meshes.size(), 0);
            for (size_t mesh = 0; mesh < model.meshes.size(); ++mesh) {
                for (const ModelPrimitive& primitive : model.meshes[mesh].primitives) {
                    for (const ModelSkinInfluence& influence : primitive.influences) {
                        for (const uint8_t joint : influence.joints) {
                            highestJoint[mesh] = std::max(highestJoint[mesh], joint);
                        }
                    }
                }
            }
            for (size_t i = 0; i < nodeOfFile.size(); ++i) {
                const ModelNode& node = model.nodes[nodeOfFile[i]];
                if (node.mesh && node.skin && highestJoint[*node.mesh] >= model.skins[*node.skin].joints.size()) {
                    return std::unexpected(Format("node {}: mesh {} names joint {}, and skin {} has {}", i, *node.mesh, highestJoint[*node.mesh], *node.skin, model.skins[*node.skin].joints.size()));
                }
            }
            return {};
        }

    }  // namespace

    std::expected<Vector<uint32_t>, String> ImportGltfSkeleton(JsonView document, const GltfBuffers& buffers, ModelData& model) {
        const auto nodes = GltfJson::ReadObjects(document, "nodes");
        const auto skins = GltfJson::ReadObjects(document, "skins");
        for (const auto* list : {&nodes, &skins}) {
            if (!*list) {
                return std::unexpected(list->error());
            }
        }

        Vector<Optional<uint32_t>> parents(nodes->size());
        const auto order = OrderNodes(*nodes, parents);
        if (!order) {
            return std::unexpected(order.error());
        }
        Vector<uint32_t> nodeOfFile(nodes->size());
        for (size_t i = 0; i < order->size(); ++i) {
            nodeOfFile[(*order)[i]] = static_cast<uint32_t>(i);
        }

        model.nodes.reserve(nodes->size());
        for (const uint32_t source : *order) {
            auto node = ReadNode((*nodes)[source], model.meshes.size(), skins->size());
            if (!node) {
                return std::unexpected(Format("node {}: {}", source, node.error()));
            }
            if (const Optional<uint32_t> parent = parents[source]) {
                node->parent = nodeOfFile[*parent];
            }
            model.nodes.push_back(std::move(*node));
        }

        model.skins.reserve(skins->size());
        for (size_t i = 0; i < skins->size(); ++i) {
            auto skin = ReadSkin((*skins)[i], buffers, nodeOfFile);
            if (!skin) {
                return std::unexpected(Format("skin {}: {}", i, skin.error()));
            }
            model.skins.push_back(std::move(*skin));
        }

        if (const auto checked = CheckInfluences(model, nodeOfFile); !checked) {
            return std::unexpected(checked.error());
        }
        return nodeOfFile;
    }

}  // namespace BECore
