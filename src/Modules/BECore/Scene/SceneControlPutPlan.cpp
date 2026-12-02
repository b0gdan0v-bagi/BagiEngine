#include "SceneControlPutPlan.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kIdKey = "id";
        constexpr StringView kTypeKey = "type";
        constexpr StringView kNameKey = "name";
        constexpr StringView kLayerKey = "layer";
        constexpr StringView kNotYet = "adding, removing, moving and reordering is not supported yet";

        String MemberPath(StringView path, StringView key) {
            return path.empty() ? String(key) : Format("{}.{}", path, key);
        }

        String ItemPath(StringView path, StringView list, size_t index) {
            return Format("{}[{}]", StringView(MemberPath(path, list)), index);
        }

        std::unexpected<ControlError> BadSnapshot(StringView path, StringView reason) {
            return std::unexpected(MakeSnapshotError(path, reason));
        }

        std::unexpected<ControlError> ReadOnly(StringView path, StringView reason) {
            return std::unexpected(MakePropertyControlError({PropertyErrorCode::read_only, Format("{}: {}", path, reason)}));
        }

        /// The ids of the snapshot, checked before anything is compared: an entry that is skipped as unchanged still takes its id
        class IdCheck {
        public:
            IdCheck(const SceneNode& target, bool isRoot) {
                if (!isRoot) {
                    _authored.insert(target.GetRuntimeId());
                }
                Collect(target);
            }

            /// The ids below @p entry; its own is the caller's
            std::expected<void, ControlError> Check(JsonView entry, StringView path) {
                const Optional<JsonView> children = entry.Find(kChildrenElementName);
                if (!children || !children->IsArray()) {
                    return {};
                }
                size_t index = 0;
                for (const JsonView child : children->Items()) {
                    const String childPath = ItemPath(path, kChildrenElementName, index++);
                    if (!child.IsObject()) {
                        return BadSnapshot(childPath, "a node entry is an object");
                    }
                    if (const Optional<JsonView> member = child.Find(kIdKey)) {
                        const Optional<int64_t> id = member->AsInt64();
                        if (!id || *id <= 0) {
                            return BadSnapshot(MemberPath(childPath, kIdKey), "an id is an integer of 1 or more");
                        }
                        if (_authored.find(static_cast<uint64_t>(*id)) == _authored.end()) {
                            return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("{}: no authored node of the subtree has the id {}", StringView(childPath), *id)));
                        }
                        if (!_seen.insert(static_cast<uint64_t>(*id)).second) {
                            return BadSnapshot(MemberPath(childPath, kIdKey), "the id stands in the snapshot twice");
                        }
                    }
                    if (const auto below = Check(child, childPath); !below) {
                        return below;
                    }
                }
                return {};
            }

        private:
            void Collect(const SceneNode& node) {
                for (const auto& child : node.GetChildren()) {
                    if (!child->IsGenerated()) {
                        _authored.insert(child->GetRuntimeId());
                        Collect(*child);
                    }
                }
            }

            HashSet<uint64_t> _authored;
            HashSet<uint64_t> _seen;
        };

        class NodePlanner {
        public:
            NodePlanner(PoolNameMode names, ScenePutPlan& plan) : _names(names), _plan(plan) {}

            std::expected<void, ControlError> PlanNode(SceneNode& node, bool isRoot, JsonView live, JsonView given, const String& path) {
                if (JsonEquals(live, given)) {
                    return {};
                }
                NodePut put{&node, {}, {}};
                Vector<String> seen;
                for (const JsonMember& member : given.Members()) {
                    String key;
                    member.key.ReadText(key);
                    const String memberPath = MemberPath(path, key);
                    if (eastl::find(seen.begin(), seen.end(), key) != seen.end()) {
                        return BadSnapshot(memberPath, "the member stands twice");
                    }
                    seen.push_back(key);
                    const StringView name = key;
                    if (name == kIdKey) {
                        continue;
                    }
                    if (isRoot && name != kChildrenElementName) {
                        return BadSnapshot(memberPath, "the entry of the scene root holds 'children' alone");
                    }
                    std::expected<void, ControlError> planned;
                    if (name == kChildrenElementName) {
                        planned = PlanChildren(node, live, member.value, path);
                    } else if (name == kComponentsElementName) {
                        planned = PlanComponents(node, live, member.value, path);
                    } else if (name == kNameKey) {
                        planned = PlanName(node, member.value, memberPath, put);
                    } else if (name == kLayerKey) {
                        planned = PlanLayer(node, member.value, memberPath, put);
                    } else {
                        planned = RequireUnchanged(node, live, name, member.value, memberPath);
                    }
                    if (!planned) {
                        return planned;
                    }
                }
                if (put.name || put.layer) {
                    _plan.nodes.push_back(put);
                }
                return {};
            }

        private:
            std::expected<void, ControlError> PlanName(const SceneNode& node, JsonView value, StringView path, NodePut& put) {
                String name;
                if (!value.ReadText(name)) {
                    return BadSnapshot(path, "a name is a string");
                }
                if (StringView(name) == node.GetName().ToStringView()) {
                    return {};
                }
                if (const auto fits = CheckClientNodeName(name); !fits) {
                    return BadSnapshot(path, Format("a name {}", StringView(fits.error())));
                }
                if (_names == PoolNameMode::SkipUnknown) {
                    return {};
                }
                const auto pooled = RequireClientName(name, _names == PoolNameMode::Intern);
                if (!pooled) {
                    return std::unexpected(pooled.error());
                }
                put.name = *pooled;
                return {};
            }

            static std::expected<void, ControlError> PlanLayer(const SceneNode& node, JsonView value, StringView path, NodePut& put) {
                const Optional<int64_t> layer = value.AsInt64();
                if (!layer || *layer < std::numeric_limits<int32_t>::min() || *layer > std::numeric_limits<int32_t>::max()) {
                    return BadSnapshot(path, "a layer is an integer of 32 bits");
                }
                if (static_cast<int32_t>(*layer) != node.GetLayer()) {
                    put.layer = static_cast<int32_t>(*layer);
                }
                return {};
            }

            /// A member no method writes: the class of the node, the file it came from, the fields of a SceneNode subclass
            static std::expected<void, ControlError> RequireUnchanged(const SceneNode& node, JsonView live, StringView key, JsonView value, StringView path) {
                const Optional<JsonView> held = live.Find(key);
                if (key == kTypeKey || key == kNodeSourceAttribute) {
                    String text;
                    if (!value.ReadText(text)) {
                        return BadSnapshot(path, "the member is a string");
                    }
                    // A snapshot leaves out the class of a plain node and an empty source
                    if (key == kTypeKey ? StringView(text) != node.GetTypeMeta().typeName : held ? !JsonEquals(*held, value) : !text.empty()) {
                        return ReadOnly(path, "the class and the source of a node cannot be changed");
                    }
                    return {};
                }
                if (!held) {
                    return BadSnapshot(path, "a node entry has no such member");
                }
                if (!JsonEquals(*held, value)) {
                    return ReadOnly(path, "a field of a node subclass cannot be changed");
                }
                return {};
            }

            std::expected<void, ControlError> PlanChildren(SceneNode& node, JsonView live, JsonView given, StringView path) {
                if (!given.IsArray()) {
                    return BadSnapshot(MemberPath(path, kChildrenElementName), "the children are an array");
                }
                SmallVector<SceneNode*, 16> nodes;
                for (const auto& child : node.GetChildren()) {
                    if (!child->IsGenerated()) {
                        nodes.push_back(child.Get());
                    }
                }
                const JsonView entries = live.Find(kChildrenElementName).value_or(JsonView());
                if (given.Size() != nodes.size() || entries.Size() != nodes.size()) {
                    return BadSnapshot(MemberPath(path, kChildrenElementName), Format("the node has {} authored children, the snapshot {}: {}", nodes.size(), given.Size(), kNotYet));
                }
                auto entry = entries.Items().begin();
                size_t index = 0;
                for (const JsonView child : given.Items()) {
                    const String childPath = ItemPath(path, kChildrenElementName, index);
                    const Optional<JsonView> id = child.Find(kIdKey);
                    if (!id || id->AsInt64() != static_cast<int64_t>(nodes[index]->GetRuntimeId())) {
                        return BadSnapshot(childPath, kNotYet);
                    }
                    if (const auto planned = PlanNode(*nodes[index], false, *entry, child, childPath); !planned) {
                        return planned;
                    }
                    ++entry;
                    ++index;
                }
                return {};
            }

            std::expected<void, ControlError> PlanComponents(SceneNode& node, JsonView live, JsonView given, StringView path) {
                if (!given.IsArray()) {
                    return BadSnapshot(MemberPath(path, kComponentsElementName), "the components are an array");
                }
                const auto& components = node.GetComponents();
                bool sameTypes = given.Size() == components.size();
                size_t index = 0;
                for (const JsonView entry : given.Items()) {
                    const String entryPath = ItemPath(path, kComponentsElementName, index);
                    String type;
                    if (const Optional<JsonView> member = entry.Find(kTypeKey); !member || !member->ReadText(type)) {
                        return BadSnapshot(entryPath, "a component entry is an object with its 'type'");
                    }
                    if (index >= components.size() || StringView(type) != components[index]->GetTypeMeta().typeName) {
                        sameTypes = false;
                        if (AbstractFactory<IComponent>::GetInstance().FindMeta(type) == nullptr) {
                            return std::unexpected(
                                MakeControlError(ReflectionControlErrors::kUnknownType, Format("{}: there is no component type '{}'", StringView(entryPath), ShownClientText(type))));
                        }
                    }
                    ++index;
                }
                if (!sameTypes) {
                    return BadSnapshot(MemberPath(path, kComponentsElementName), Format("the node has other components, or in another order: {}", kNotYet));
                }
                const JsonView entries = live.Find(kComponentsElementName).value_or(JsonView());
                if (entries.Size() != components.size()) {
                    return std::unexpected(MakeControlError(ControlErrors::kInternalError, "a node did not save an entry for each of its components"));
                }
                auto entry = entries.Items().begin();
                index = 0;
                for (const JsonView wanted : given.Items()) {
                    if (!JsonEquals(*entry, wanted)) {
                        if (const auto planned = PlanComponentPut(*components[index], *entry, wanted, ItemPath(path, kComponentsElementName, index), _names, _plan.components); !planned) {
                            return planned;
                        }
                    }
                    ++entry;
                    ++index;
                }
                return {};
            }

            PoolNameMode _names;
            ScenePutPlan& _plan;
        };

    }  // namespace

    std::expected<ScenePutPlan, ControlError> PlanScenePut(SceneNode& target, bool isRoot, JsonView live, JsonView given, PoolNameMode names) {
        if (const auto ids = IdCheck(target, isRoot).Check(given, {}); !ids) {
            return std::unexpected(ids.error());
        }
        ScenePutPlan plan;
        if (const auto planned = NodePlanner(names, plan).PlanNode(target, isRoot, live, given, {}); !planned) {
            return std::unexpected(planned.error());
        }
        return plan;
    }

}  // namespace BECore
