#include "SceneControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlAnswers.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodePath.h>
#include <Events/SceneEvents.h>

namespace BECore {

    namespace {

        /// What the handlers of one registration share
        struct SceneSource : RefCounted {
            SceneSource(SceneProvider provider, SceneAuthoringProvider authoringProvider, SceneEditHistory* editHistory)
                : find(std::move(provider)), authoring(std::move(authoringProvider)), history(editHistory) {}

            /// The history the registration was given, else the one of CoreManager, asked at each call
            [[nodiscard]] SceneEditHistory& GetHistory() const {
                return history != nullptr ? *history : CoreManager::GetSceneEditHistory();
            }

            SceneProvider find;
            SceneAuthoringProvider authoring;
            SceneEditHistory* history = nullptr;
        };

        /// The nodes of a subtree as `scene_tree` lists them
        class TreeListing {
        public:
            TreeListing(SceneTreeAnswer& answer, size_t limit) : _answer(answer), _limit(limit) {}

            /// Adds @p node, whose segment ends _path and which is @p depth segments long, and then its descendants
            void Add(const SceneNode& node, size_t depth) {
                if (depth > SceneNodePathLimits::kMaxSegments || _path.size() > SceneNodePathLimits::kMaxPathBytes) {
                    _answer.truncated = true;  // a path that could not be read back is not listed
                    return;
                }
                SceneTreeNodeAnswer entry;
                entry.components.reserve(node.GetComponents().size());
                for (const auto& component : node.GetComponents()) {
                    entry.components.push_back(TextView(component->GetTypeMeta().typeName));
                }
                entry.id = node.GetRuntimeId();
                entry.layer = node.GetLayer();
                entry.name = TextView(node.GetName().ToStringView());
                entry.path = ArenaString(_path.data(), _path.size());
                _answer.nodes.push_back(std::move(entry));
                AddChildren(node, depth, true);
            }

            void AddChildren(const SceneNode& node, size_t depth, bool separate) {
                for (const auto& child : node.GetChildren()) {
                    if (_answer.nodes.size() >= _limit) {
                        _answer.truncated = true;
                        return;
                    }
                    const size_t length = _path.size();
                    if (separate) {
                        _path.push_back('/');
                    }
                    AppendSceneNodeSegment(_path, *child);
                    Add(*child, depth + 1);
                    _path.resize(length);
                }
            }

            /// Lists @p start and its descendants
            void AddFrom(const SceneNode& start) {
                AppendSceneNodePath(_path, start);
                size_t depth = 0;
                for (const SceneNode* node = &start; node->GetParent() != nullptr; node = node->GetParent()) {
                    ++depth;
                }
                Add(start, depth);
            }

        private:
            SceneTreeAnswer& _answer;
            const size_t _limit;
            String _path;
        };

        /// `{component, id, node, path, value}`. By hand: `value` is a `PropertyValue`, written as the bare scalar
        void WriteFieldAnswer(JsonWriter& writer, StringView component, const NamedSceneNode& node, StringView path, const PropertyValue& value) {
            writer.BeginObject();
            writer.Member("component", component);
            writer.Member("id", node.id);
            writer.Member("node", StringView(node.path));
            writer.Member("path", path);
            writer.Key("value");
            WritePropertyValue(writer, value);
            writer.EndObject();
        }

        void HandleSceneTree(ControlCall& call, SceneSource& source) {
            const auto limit = ReadParamCount(call.Params(), "limit", SceneControlLimits::kDefaultTreeNodes, 1, SceneControlLimits::kMaxTreeNodes);
            if (!limit) {
                call.Fail(limit.error());
                return;
            }
            Optional<SceneNodeRef> startRef;
            if (FindParam(call.Params(), "node")) {
                auto ref = RequireParamNode(call.Params());
                if (!ref) {
                    call.Fail(ref.error());
                    return;
                }
                startRef = std::move(*ref);
            }
            const auto scene = RequireActiveScene(source.find);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            SceneTreeAnswer answer;
            answer.scene = TextView((*scene)->GetName().ToStringView());
            TreeListing listing(answer, *limit);
            if (startRef) {
                const auto start = RequireSceneNode(**scene, std::move(*startRef));
                if (!start) {
                    call.Fail(start.error());
                    return;
                }
                listing.AddFrom(*start->node);
            } else {
                listing.AddChildren((*scene)->GetRootNode(), 0, false);
            }
            call.ReplyObject(answer);
        }

        void HandleSceneGet(ControlCall& call, SceneSource& source) {
            const auto request = ReadComponentRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            Optional<String> path;
            if (FindParam(call.Params(), "path")) {
                auto text = RequireParamString(call.Params(), "path");
                if (!text) {
                    call.Fail(text.error());
                    return;
                }
                path = std::move(*text);
            }
            const auto target = RequireComponent(source.find, *request);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            if (!path) {
                call.Reply([&](JsonWriter& writer) {
                    writer.BeginObject();
                    writer.Member("component", StringView(request->component));
                    writer.Key("fields");
                    target->component->WriteJson(writer);
                    writer.Member("id", target->node.id);
                    writer.Member("node", StringView(target->node.path));
                    writer.EndObject();
                });
                return;
            }
            const auto value = GetProperty(TypedRef::Of(*target->component), *path);
            if (!value) {
                call.Fail(MakePropertyControlError(value.error()));
                return;
            }
            call.Reply([&](JsonWriter& writer) { WriteFieldAnswer(writer, request->component, target->node, *path, *value); });
        }

        void HandleSceneSet(ControlCall& call, ControlService& service, SceneSource& source) {
            const auto request = ReadComponentRequest(call.Params());
            if (!request) {
                call.Fail(request.error());
                return;
            }
            const auto path = RequireParamString(call.Params(), "path");
            if (!path) {
                call.Fail(path.error());
                return;
            }
            const auto value = ReadPropertyValue(call.Params());
            if (!value) {
                call.Fail(value.error());
                return;
            }
            const auto target = RequireComponent(source.find, *request);
            if (!target) {
                call.Fail(target.error());
                return;
            }
            const bool authoring = source.authoring && source.authoring();
            // What a save leaves out is no edit of the scene: written with no step and no unsaved mark
            const bool authored = RequireAuthoredNode(target->node).has_value();
            SceneEditHistory& history = source.GetHistory();
            Scene& scene = *target->scene;
            IComponent& component = *target->component;
            const std::expected<PropertyValue, PropertyError> before = GetProperty(TypedRef::Of(component), *path);
            SceneEditCapture capture;
            IComponent* const edited[] = {&component};
            if (authored) {
                history.BeginEdit(scene, capture, edited);
            }
            if (const auto written = WriteComponentField(component, *path, *value, authoring); !written) {
                call.Fail(MakePropertyControlError(written.error()));
                return;
            }
            // A path starts with the name of a field of the component: what a write succeeded through
            const StringView field = StringView(*path).substr(0, StringView(*path).find_first_of(".["));
            component.OnPropertyWritten(field);
            const StringView type = component.GetTypeMeta().typeName;
            if (authored) {
                // No merge target: one write is one step, and no gesture joins it
                if (!history.CommitEdit(scene, capture, Format("Set {} of {}", field, type))) {
                    const std::expected<PropertyValue, PropertyError> after = GetProperty(TypedRef::Of(component), *path);
                    if (!before || !after || *before != *after) {
                        history.MarkChangedOutside();  // a field the history cannot capture
                    }
                }
            }
            // The answer is what the field holds now, which the component may have changed
            const auto readBack = GetProperty(TypedRef::Of(*target->component), *path);
            if (!readBack) {
                call.Fail(ControlErrors::kInternalError, Format("the value was written but cannot be read back: {}", readBack.error().message));
                return;
            }
            ReportNodeTouched(service, *target->node.node, type, field);
            if (!authored) {
                SceneEvents::SceneNodeEditedEvent::Emit(target->scene, target->node.node);
            }
            call.Reply([&](JsonWriter& writer) { WriteFieldAnswer(writer, request->component, target->node, *path, *readBack); });
        }

    }  // namespace

    void RegisterSceneControl(ControlService& service, SceneProvider activeScene, SceneAuthoringProvider authoring, SceneEditHistory* history) {
        const IntrusivePtr<SceneSource> source = New<SceneSource>(std::move(activeScene), std::move(authoring), history);
        service.RegisterHandler("scene_tree", [source](ControlCall& call) { HandleSceneTree(call, *source); });
        service.RegisterHandler("scene_get", [source](ControlCall& call) { HandleSceneGet(call, *source); });
        service.RegisterHandler("scene_set", [&service, source](ControlCall& call) { HandleSceneSet(call, service, *source); });

        const ControlParamInfo node{"node", "any", true,
                                    "The node: its path (a string: names below the scene root joined by '/', '[n]' for a later namesake) or its id (an integer, as scene_tree lists it)"};
        const ControlParamInfo component{"component", "string", true, "The type name of a component of the node"};
        const ControlParamInfo index{"index", "integer", false, "Which component of that type, from 0"};
        service.DescribeMethod("scene_tree", {"The nodes of the active scene with their paths, ids, layers and component types",
                                              {{"node", "any", false, "The path (a string) or the id (an integer) of a node: only it and what is below it"},
                                               {"limit", "integer", false, Format("The most nodes to list, {} by default", SceneControlLimits::kDefaultTreeNodes)}},
                                              /*quiet=*/true});
        service.DescribeMethod("scene_get", {"The fields of a component of a node, or one of them by its path",
                                             {node, component, index, {"path", "string", false, "The field, as in get_property; all fields without it"}},
                                             /*quiet=*/true});
        service.DescribeMethod("scene_set", {"Writes a field of a component of a node, as an edit in the inspector does",
                                             {node,
                                              component,
                                              index,
                                              {"path", "string", true, "The field, as in set_property"},
                                              {"value", "any", true, "A boolean, a number or a string; outside the editor run mode a name field takes only a text the program knows"}}});
    }

    void ReportNodeTouched(ControlService& service, const SceneNode& node, StringView component, StringView field) {
        service.ReportTouch(node.GetRuntimeId(), component, field);
    }

    void ReportNodeTouched(const SceneNode& node, StringView component, StringView field) {
        ReportNodeTouched(CoreManager::GetControlService(), node, component, field);
    }

}  // namespace BECore
