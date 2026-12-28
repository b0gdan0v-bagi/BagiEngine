#include "SceneControlStructure.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/NodeFileEdit/NodeFileReferences.h>
#include <BECore/Scene/NodeFileImages.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlPutPlan.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>
#include <Events/SceneEvents.h>
#include <Generated/SceneControlStructure.gen.hpp>

namespace BECore {

    namespace {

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

        /// The member `name`: what a node may be called
        std::expected<String, ControlError> ReadNodeName(JsonView params) {
            auto name = RequireParamString(params, "name");
            if (!name) {
                return name;
            }
            if (const auto named = CheckClientNodeName(*name); !named) {
                return RefuseInvalidParams(Format("'name' {}", named.error()));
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
                return RefuseInvalidParams("'index' has to be an integer of 0 or more");
            }
            return static_cast<size_t>(*index);
        }

        /// The member `layer` of a new node: 0 when absent
        std::expected<int32_t, ControlError> ReadNewLayer(JsonView params) {
            if (!FindParam(params, "layer")) {
                return 0;
            }
            const Optional<int64_t> layer = GetParamInt(params, "layer");
            if (!layer || *layer < std::numeric_limits<int32_t>::min() || *layer > std::numeric_limits<int32_t>::max()) {
                return RefuseInvalidParams("'layer' has to be an integer of 32 bits");
            }
            return static_cast<int32_t>(*layer);
        }

        /// The member `components` of a new node. A new name goes into the pool only when everything else of them has passed, so this checks and takes
        /// none while @p authoring; LoadNewNodeComponents() with `Intern` then takes them
        std::expected<Vector<IntrusivePtr<IComponent>>, ControlError> ReadNewComponents(JsonView params, bool authoring) {
            const Optional<JsonView> given = FindParam(params, "components");
            if (!given) {
                return Vector<IntrusivePtr<IComponent>>{};
            }
            return LoadNewNodeComponents(*given, authoring ? PoolNameMode::SkipUnknown : PoolNameMode::KnownOnly);
        }

        /// The members `x`, `y` and, 0 without it, `z` of the member @p name of @p params
        std::expected<Optional<Vec3>, ControlError> ReadOffset(JsonView params, StringView name) {
            const Optional<JsonView> given = FindParam(params, name);
            if (!given) {
                return Optional<Vec3>{};
            }
            constexpr Array<StringView, 3> kAxes = {"x", "y", "z"};
            const Optional<double> x = GetParamNumber(*given, kAxes[0]);
            const Optional<double> y = GetParamNumber(*given, kAxes[1]);
            const Optional<double> z = FindParam(*given, kAxes[2]) ? GetParamNumber(*given, kAxes[2]) : Optional<double>{0.0};
            if (!x || !y || !z || CheckParamNames(*given, name, {kAxes.data(), kAxes.size()})) {
                return RefuseInvalidParams(Format("'{}' has to be an object {{x, y, z?}} of numbers", name));
            }
            constexpr double kLimit = std::numeric_limits<float>::max();
            if (std::abs(*x) > kLimit || std::abs(*y) > kLimit || std::abs(*z) > kLimit) {
                return RefuseInvalidParams(Format("'{}' is out of the range of a position", name));
            }
            return Optional<Vec3>{Vec3{static_cast<float>(*x), static_cast<float>(*y), static_cast<float>(*z)}};
        }

        /// Where the copies of `scene_duplicate_node` go. The original is the first cell of the row or the grid
        struct CopyLayout {
            size_t count = 1;
            size_t columns = 0;  ///< 0: one row
            Optional<Vec3> step;
            Vec3 rowStep{};

            /// How far the copy @p index, from 1, stands from the original
            [[nodiscard]] Vec3 OffsetOf(size_t index) const {
                const size_t column = columns == 0 ? index : index % columns;
                const size_t row = columns == 0 ? 0 : index / columns;
                return *step * static_cast<float>(column) + rowStep * static_cast<float>(row);
            }
        };

        std::expected<CopyLayout, ControlError> ReadCopyLayout(JsonView params) {
            CopyLayout layout;
            const auto count = ReadParamCount(params, "count", 1, 1, SceneControlLimits::kMaxCopies);
            if (!count) {
                return std::unexpected(count.error());
            }
            layout.count = *count;
            const auto step = ReadOffset(params, "step");
            if (!step) {
                return std::unexpected(step.error());
            }
            layout.step = *step;
            const auto rowStep = ReadOffset(params, "rowStep");
            if (!rowStep) {
                return std::unexpected(rowStep.error());
            }
            const bool grid = FindParam(params, "columns").has_value();
            if (grid != rowStep->has_value() || (grid && !layout.step)) {
                return RefuseInvalidParams("a grid takes 'columns', 'step' and 'rowStep' together");
            }
            if (grid) {
                const auto columns = ReadParamCount(params, "columns", 1, 1, SceneControlLimits::kMaxCopies + 1);
                if (!columns) {
                    return std::unexpected(columns.error());
                }
                layout.columns = *columns;
                layout.rowStep = **rowStep;
            }
            return layout;
        }

        /// Whether every copy of a node at @p origin gets a finite position: a save cannot give back any other
        [[nodiscard]] bool PlacesAreFinite(const CopyLayout& layout, const Vec3& origin) {
            for (size_t i = 1; i <= layout.count; ++i) {
                if (!(origin + layout.OffsetOf(i)).IsFinite()) {
                    return false;
                }
            }
            return true;
        }

        /// The levels of the subtree of @p node: 1 for a leaf
        size_t HeightOf(const SceneNode& node) {
            size_t below = 0;
            for (const auto& child : node.GetChildren()) {
                below = eastl::max(below, HeightOf(*child));
            }
            return below + 1;
        }

        void ReplyNode(ControlCall& call, uint64_t id, StringView path) {
            SceneStructureNodeAnswer answer;
            answer.id = id;
            answer.node.assign(path.data(), path.size());
            call.ReplyObject(answer);
        }

        /// What an answer calls @p node
        void FillNode(uint64_t& id, ArenaString& path, const SceneNode& node) {
            String text;
            AppendSceneNodePath(text, node);
            id = node.GetRuntimeId();
            path.assign(text.data(), text.size());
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
            auto parentRef = ReadParamParent(call.Params());
            if (!parentRef) {
                call.Fail(parentRef.error());
                return;
            }
            const auto index = ReadSiblingIndex(call.Params());
            if (!index) {
                call.Fail(index.error());
                return;
            }
            const auto layer = ReadNewLayer(call.Params());
            if (!layer) {
                call.Fail(layer.error());
                return;
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            const auto parent = RequireParentNode(**scene, std::move(*parentRef));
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
            const bool authoring = source.IsAuthoring();
            auto components = ReadNewComponents(call.Params(), authoring);
            if (!components) {
                call.Fail(components.error());
                return;
            }
            const auto pooled = RequireClientName(*name, authoring);
            if (!pooled) {
                call.Fail(pooled.error());
                return;
            }
            // The load that fills the pool is last: the pool never frees
            if (const Optional<JsonView> given = FindParam(call.Params(), "components"); given && authoring) {
                components = LoadNewNodeComponents(*given, PoolNameMode::Intern);
                if (!components) {
                    call.Fail(components.error());
                    return;
                }
            }
            PlacedNode placed{AbstractFactory<SceneNode>::GetInstance().Create(SceneNode::GetStaticTypeName()), true, std::move(*components)};
            if (placed.node) {
                placed.node->SetName(*pooled);
                placed.node->SetLayer(*layer);
            }
            if (!placed.node || !InsertNewNode(**scene, source.history, placed, *parent->node, *index)) {
                call.Fail(ControlErrors::kInternalError, "the node was not added");
                return;
            }
            SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            ReportAndReply(call, service, *placed.node);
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
            auto parentRef = ReadParamParent(call.Params(), /*required=*/true);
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
            const auto parent = RequireParentNode(**scene, std::move(*parentRef));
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
            const auto nodeFiles = [](StringView path, pugi::xml_document& out, String& error) { return CoreManager::GetNodeFileImages().MakeLoader()(path, out, error); };
            const std::expected<bool, String> moved = MoveNodeKeepingReferences(source.history, **scene, *named->node, parent->node, *index, nodeFiles);
            if (!moved) {
                call.Fail(ControlErrors::kInvalidParams, moved.error());
                return;
            }
            // False here means the node is at that place already
            if (*moved) {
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

        /// The place of @p node among the children of its parent
        size_t SiblingPlaceOf(const SceneNode& node) {
            const auto& siblings = node.GetParent()->GetChildren();
            const auto found = eastl::find_if(siblings.begin(), siblings.end(), [&node](const IntrusivePtr<SceneNode>& child) { return child.Get() == &node; });
            return static_cast<size_t>(found - siblings.begin());
        }

        /// Moves @p copy by @p offset from where its transform is, as an edit
        void Displace(Scene& scene, SceneEditHistory& history, SceneNode& copy, const Vec3& offset) {
            TransformComponent& transform = *copy.GetComponent<TransformComponent>();
            SceneEditCapture capture;
            IComponent* const edited[] = {&transform};
            history.BeginEdit(scene, capture, edited);
            transform.SetPosition(transform.GetPosition() + offset);
            history.CommitEdit(scene, capture, "Place a copy");
        }

        /// The copies of @p original as @p layout says, in their order after it, each renamed to @p name; in the group of the caller. Short of the count
        /// when a copy was not made
        Vector<IntrusivePtr<SceneNode>> MakeCopies(Scene& scene, SceneEditHistory& history, SceneNode& original, const CopyLayout& layout, Optional<PoolString> name) {
            Vector<IntrusivePtr<SceneNode>> copies;
            copies.reserve(layout.count);
            for (size_t i = 1; i <= layout.count; ++i) {
                IntrusivePtr<SceneNode> copy = history.DuplicateNode(scene, original);
                if (!copy) {
                    break;
                }
                // A duplicate stands right after its original, ahead of the copies made before it
                history.MoveNode(scene, *copy, original.GetParent(), SiblingPlaceOf(original) + i);
                if (name) {
                    history.RenameNode(scene, *copy, *name);
                }
                if (layout.step) {
                    Displace(scene, history, *copy, layout.OffsetOf(i));
                }
                copies.push_back(std::move(copy));
            }
            return copies;
        }

        void HandleSceneDuplicateNode(ControlCall& call, ControlService& service, StructureSource& source) {
            auto ref = RequireParamNode(call.Params());
            if (!ref) {
                call.Fail(ref.error());
                return;
            }
            Optional<String> name;
            if (FindParam(call.Params(), "name")) {
                auto read = ReadNodeName(call.Params());
                if (!read) {
                    call.Fail(read.error());
                    return;
                }
                name = std::move(*read);
            }
            const auto layout = ReadCopyLayout(call.Params());
            if (!layout) {
                call.Fail(layout.error());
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
            if (layout->step && !named->node->GetComponent<TransformComponent>()) {
                call.Fail(ControlErrors::kInvalidParams, "'step' moves a TransformComponent, which the node does not have");
                return;
            }
            if (layout->step && !PlacesAreFinite(*layout, named->node->GetComponent<TransformComponent>()->GetPosition())) {
                call.Fail(ControlErrors::kInvalidParams, "'count', 'step' and 'rowStep' put a copy out of the range of a position");
                return;
            }
            Optional<PoolString> pooled;
            if (name) {
                const auto known = RequireClientName(*name, source.IsAuthoring());
                if (!known) {
                    call.Fail(known.error());
                    return;
                }
                pooled = *known;
            }
            // All of it is one step, nested into the group of the caller when one is open
            source.history.BeginGroup(**scene, Format("Duplicate {}", named->node->GetName().CStr()));
            const Vector<IntrusivePtr<SceneNode>> copies = MakeCopies(**scene, source.history, *named->node, *layout, pooled);
            source.history.EndGroup();
            if (!copies.empty()) {
                SceneEvents::SceneStructureEditedEvent::Emit(*scene);
            }
            if (copies.size() != layout->count) {
                call.Fail(ControlErrors::kInternalError, "the node was not duplicated");
                return;
            }
            // Once all are made: a later namesake changes what a path ends in
            SceneStructureCopyAnswer answer;
            const bool listed = FindParam(call.Params(), "count").has_value();
            if (listed) {
                answer.copies.emplace();
            }
            for (const IntrusivePtr<SceneNode>& copy : copies) {
                ReportNodeTouched(service, *copy);
                if (listed) {
                    SceneStructureNodeAnswer& entry = answer.copies->emplace_back();
                    FillNode(entry.id, entry.node, *copy);
                }
            }
            FillNode(answer.id, answer.node, *copies.front());
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterSceneStructureControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory& history) {
        const IntrusivePtr<StructureSource> source = New<StructureSource>(std::move(activeScene), std::move(authoring), history);
        service.RegisterHandler("scene_add_node", [&service, source](ControlCall& call) { HandleSceneAddNode(call, service, *source); });
        service.RegisterHandler("scene_remove_node", [&service, source](ControlCall& call) { HandleSceneRemoveNode(call, service, *source); });
        service.RegisterHandler("scene_move_node", [&service, source](ControlCall& call) { HandleSceneMoveNode(call, service, *source); });
        service.RegisterHandler("scene_rename_node", [&service, source](ControlCall& call) { HandleSceneRenameNode(call, service, *source); });
        service.RegisterHandler("scene_duplicate_node", [&service, source](ControlCall& call) { HandleSceneDuplicateNode(call, service, *source); });

        const ControlParamInfo node{"node", "any", true, "The path (a string) or the id (an integer) of the node, as in scene_get"};
        const ControlParamInfo name{"name", "string", true, "The name of the node; outside the editor run mode one the program knows"};
        const ControlParamInfo index{"index", "integer", false, "The place among the children of the parent, from 0; the last without it"};
        service.DescribeMethod("scene_add_node", {"Adds a node to the active scene, with its components when given, as one undoable edit",
                                                  {name,
                                                   {"parent", "any", false, "The path or the id of the parent; the scene root without it or when null"},
                                                   index,
                                                   {"layer", "integer", false, "The draw layer, 0 without it"},
                                                   {"components", "array", false, "Component entries as scene_snapshot writes them"}}});
        service.DescribeMethod("scene_remove_node", {"Removes a node of the active scene and what is below it, as an undoable edit", {node}});
        service.DescribeMethod("scene_move_node", {"Gives a node of the active scene another parent or place, as an undoable edit",
                                                   {node, {"parent", "any", true, "The path or the id of the new parent; null for the scene root"}, index}});
        service.DescribeMethod("scene_rename_node", {"Renames a node of the active scene, as an undoable edit", {node, name}});
        service.DescribeMethod("scene_duplicate_node",
                               {"Copies a node of the active scene with what is below it, right after it, as one undoable edit; answers the copy",
                                {node,
                                 {"name", "string", false, "The name of each copy, which is called 'Name (copy)' without it; outside the editor run mode one the program knows"},
                                 {"count", "integer", false, Format("How many copies, 1 without it, at most {}", SceneControlLimits::kMaxCopies)},
                                 {"step", "object", false, "{x, y, z?} added to the TransformComponent place for each next copy; the original is the first of the row"},
                                 {"columns", "integer", false, "Copies fill a grid of that many columns, the original in the first cell; needs step and rowStep"},
                                 {"rowStep", "object", false, "{x, y, z?} added for each next row of a grid"}}});
    }

}  // namespace BECore
