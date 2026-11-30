#include "SceneControlStructure.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlStructure.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kParentParam = "parent";
        /// DEL, the one control character above the space
        constexpr char kDelete = 0x7F;

        /// What the handlers of one registration share
        struct StructureSource : RefCounted {
            StructureSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory& edits)
                : find(std::move(provider)), authoring(std::move(authoringProvider)), history(edits) {}

            [[nodiscard]] bool IsAuthoring() {
                return authoring && authoring();
            }

            SceneProvider find;
            SceneAuthoringProvider authoring;
            SceneEditHistory& history;
        };

        std::unexpected<ControlError> BadParams(String message) {
            return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, std::move(message)));
        }

        /// The member `name`: what a node may be called
        std::expected<String, ControlError> ReadNodeName(JsonView params) {
            auto name = RequireParamString(params, "name");
            if (!name) {
                return name;
            }
            // The bytes of a UTF-8 sequence are negative where `char` is signed, so they are compared unsigned
            const bool control = eastl::any_of(name->begin(), name->end(), [](char c) { return static_cast<unsigned char>(c) < ' ' || c == kDelete; });
            if (name->size() > SceneNode::kMaxNameBytes || control || name->find_first_not_of(' ') == String::npos) {
                return BadParams(Format("'name' has to be 1 to {} bytes, not all spaces, with no control character", SceneNode::kMaxNameBytes));
            }
            return name;
        }

        /// The member `index`: a place among siblings, past the last one when absent
        std::expected<size_t, ControlError> ReadSiblingIndex(JsonView params) {
            if (!FindParam(params, "index")) {
                return Scene::kAppend;
            }
            const Optional<int64_t> index = GetParamInt(params, "index");
            if (!index || *index < 0) {
                return BadParams("'index' has to be an integer of 0 or more");
            }
            return static_cast<size_t>(*index);
        }

        /// The member `parent`: no ref for the scene root, which `null` names, and an absent member too unless it is @p required
        std::expected<Optional<SceneNodeRef>, ControlError> ReadParent(JsonView params, bool required) {
            const Optional<JsonView> member = FindParam(params, kParentParam);
            if (!member && required) {
                return BadParams(Format("'{}' has to name a node, or be null for the scene root", kParentParam));
            }
            if (!member || member->IsNull()) {
                return Optional<SceneNodeRef>{};
            }
            auto ref = RequireParamNode(params, kParentParam);
            if (!ref) {
                return std::unexpected(std::move(ref.error()));
            }
            return Optional<SceneNodeRef>{std::move(*ref)};
        }

        std::expected<NamedSceneNode, ControlError> RequireParent(Scene& scene, Optional<SceneNodeRef> ref) {
            if (!ref) {
                return NamedSceneNode{&scene.GetRootNode(), scene.GetRootNode().GetRuntimeId(), {}};
            }
            return RequireSceneNode(scene, std::move(*ref), kParentParam);
        }

        /// The segments of the path of @p node: 0 for the root
        size_t DepthOf(const SceneNode& node) {
            size_t depth = 0;
            for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
                ++depth;
            }
            return depth;
        }

        /// The levels of the subtree of @p node: 1 for a leaf
        size_t HeightOf(const SceneNode& node) {
            size_t below = 0;
            for (const auto& child : node.GetChildren()) {
                below = eastl::max(below, HeightOf(*child));
            }
            return below + 1;
        }

        /// A tree deeper than a path names is out of reach of the requests, and the walks of a tree recurse once per level
        std::expected<void, ControlError> RequireDepth(const SceneNode& parent, size_t height) {
            if (DepthOf(parent) + height > SceneNodePathLimits::kMaxSegments) {
                return BadParams(Format("the tree would be deeper than the {} levels a path names", SceneNodePathLimits::kMaxSegments));
            }
            return {};
        }

        void ReplyNode(ControlCall& call, uint64_t id, StringView path) {
            SceneStructureNodeAnswer answer;
            answer.id = id;
            answer.node.assign(path.data(), path.size());
            call.ReplyObject(answer);
        }

        /// The touch and the answer of a call that left @p node in the tree
        void ReportAndReply(ControlCall& call, ControlService& service, const SceneNode& node) {
            ReportNodeTouched(service, node);
            String path;
            AppendSceneNodePath(path, node);
            ReplyNode(call, node.GetRuntimeId(), path);
        }

        void HandleSceneAddNode(ControlCall& call, ControlService& service, StructureSource& source) {
            const auto name = ReadNodeName(call.Params());
            if (!name) {
                call.Fail(name.error());
                return;
            }
            auto parentRef = ReadParent(call.Params(), /*required=*/false);
            if (!parentRef) {
                call.Fail(parentRef.error());
                return;
            }
            const auto index = ReadSiblingIndex(call.Params());
            if (!index) {
                call.Fail(index.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto parent = RequireParent(**scene, std::move(*parentRef));
            if (!parent) {
                call.Fail(parent.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(*parent); !authored) {
                call.Fail(authored.error());
                return;
            }
            if (const auto fits = RequireDepth(*parent->node, 1); !fits) {
                call.Fail(fits.error());
                return;
            }
            const auto pooled = RequireClientName(*name, source.IsAuthoring());
            if (!pooled) {
                call.Fail(pooled.error());
                return;
            }
            const IntrusivePtr<SceneNode> node = source.history.AddNode(**scene, *pooled, parent->node, *index);
            if (!node) {
                call.Fail(ControlErrors::kInternalError, "the node was not added");
                return;
            }
            SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            ReportAndReply(call, service, *node);
        }

        void HandleSceneRemoveNode(ControlCall& call, ControlService& service, StructureSource& source) {
            auto ref = RequireParamNode(call.Params());
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto named = RequireSceneNode(**scene, std::move(*ref));
            if (!named) {
                call.Fail(named.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(*named); !authored) {
                call.Fail(authored.error());
                return;
            }
            if (!source.history.RemoveNode(**scene, *named->node)) {
                call.Fail(ControlErrors::kInternalError, "the node was not removed");
                return;
            }
            // The node is gone: only its id and the path it had are used from here on
            SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            service.ReportTouch(named->id);
            ReplyNode(call, named->id, named->path);
        }

        void HandleSceneMoveNode(ControlCall& call, ControlService& service, StructureSource& source) {
            auto ref = RequireParamNode(call.Params());
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            // An omitted parent must not send a node to the top level
            auto parentRef = ReadParent(call.Params(), /*required=*/true);
            if (!parentRef) {
                call.Fail(parentRef.error());
                return;
            }
            const auto index = ReadSiblingIndex(call.Params());
            if (!index) {
                call.Fail(index.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto named = RequireSceneNode(**scene, std::move(*ref));
            if (!named) {
                call.Fail(named.error());
                return;
            }
            const auto parent = RequireParent(**scene, std::move(*parentRef));
            if (!parent) {
                call.Fail(parent.error());
                return;
            }
            for (const NamedSceneNode* const end : {&*named, &*parent}) {
                if (const auto authored = RequireAuthoredNode(*end); !authored) {
                    call.Fail(authored.error());
                    return;
                }
            }
            if (parent->node == named->node || parent->node->IsDescendantOf(*named->node)) {
                call.Fail(ControlErrors::kInvalidParams, "a node cannot move into itself or below itself");
                return;
            }
            if (const auto fits = RequireDepth(*parent->node, HeightOf(*named->node)); !fits) {
                call.Fail(fits.error());
                return;
            }
            // False here means the node is at that place already
            if (source.history.MoveNode(**scene, *named->node, parent->node, *index)) {
                SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            }
            ReportAndReply(call, service, *named->node);
        }

        void HandleSceneRenameNode(ControlCall& call, ControlService& service, StructureSource& source) {
            auto ref = RequireParamNode(call.Params());
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            const auto name = ReadNodeName(call.Params());
            if (!name) {
                call.Fail(name.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto named = RequireSceneNode(**scene, std::move(*ref));
            if (!named) {
                call.Fail(named.error());
                return;
            }
            if (const auto authored = RequireAuthoredNode(*named); !authored) {
                call.Fail(authored.error());
                return;
            }
            const auto pooled = RequireClientName(*name, source.IsAuthoring());
            if (!pooled) {
                call.Fail(pooled.error());
                return;
            }
            // False here means the node is called so already
            if (source.history.RenameNode(**scene, *named->node, *pooled)) {
                SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            }
            ReportAndReply(call, service, *named->node);
        }

    }  // namespace

    void RegisterSceneStructureControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history) {
        const IntrusivePtr<StructureSource> source = New<StructureSource>(std::move(activeScene), std::move(authoring), history);
        service.RegisterHandler("scene_add_node", [&service, source](ControlCall& call) { HandleSceneAddNode(call, service, *source); });
        service.RegisterHandler("scene_remove_node", [&service, source](ControlCall& call) { HandleSceneRemoveNode(call, service, *source); });
        service.RegisterHandler("scene_move_node", [&service, source](ControlCall& call) { HandleSceneMoveNode(call, service, *source); });
        service.RegisterHandler("scene_rename_node", [&service, source](ControlCall& call) { HandleSceneRenameNode(call, service, *source); });

        const ControlParamInfo node{"node", "any", true, "The path (a string) or the id (an integer) of the node, as in scene_get"};
        const ControlParamInfo name{"name", "string", true, "The name of the node; outside the editor run mode one the program knows"};
        const ControlParamInfo index{"index", "integer", false, "The place among the children of the parent, from 0; the last without it"};
        service.DescribeMethod("scene_add_node", {"Adds a node to the active scene, as an undoable edit",
                                                  {name, {"parent", "any", false, "The path or the id of the parent; the scene root without it or when null"}, index}});
        service.DescribeMethod("scene_remove_node", {"Removes a node of the active scene and what is below it, as an undoable edit", {node}});
        service.DescribeMethod("scene_move_node", {"Gives a node of the active scene another parent or place, as an undoable edit",
                                                   {node, {"parent", "any", true, "The path or the id of the new parent; null for the scene root"}, index}});
        service.DescribeMethod("scene_rename_node", {"Renames a node of the active scene, as an undoable edit", {node, name}});
    }

}  // namespace BECore
