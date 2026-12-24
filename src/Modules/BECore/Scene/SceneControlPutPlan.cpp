#include "SceneControlPutPlan.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/JsonViewOps.h>
#include <BECore/Control/ReflectionControl.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/Reflection/AbstractFactory.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlNode.h>
#include <BECore/Scene/SceneControlPutNew.h>
#include <BECore/Scene/SceneControlPutRules.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodePath.h>
#include <EASTL/algorithm.h>

namespace BECore {

    namespace {

        constexpr StringView kIdKey = "id";
        constexpr StringView kTypeKey = "type";
        constexpr StringView kNameKey = "name";
        constexpr StringView kLayerKey = "layer";
        /// What tells apart the components of a type that allows several: one without the member is matched by its order
        constexpr StringView kIdentityKey = "script";
        constexpr StringView kOrderReason = "the order of the components of a node cannot change; scene_move_component moves one among those of its type";
        constexpr StringView kCountReason = "the node holds several components of this type, which allows one: their number cannot change";
        /// The faulty entries whose findings one refusal names
        constexpr size_t kMaxFaultyEntries = 5;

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

        std::unexpected<ControlError> UnknownType(StringView path, StringView kind, StringView type) {
            return std::unexpected(MakeControlError(ReflectionControlErrors::kUnknownType, Format("{}: there is no {} type '{}'", path, kind, ShownClientText(type))));
        }

        /// The segments of the path of @p node: 0 for the root
        size_t DepthOf(const SceneNode& node) {
            size_t depth = 0;
            for (const SceneNode* above = node.GetParent(); above != nullptr; above = above->GetParent()) {
                ++depth;
            }
            return depth;
        }

        /// A tree deeper than a path names is out of reach of the requests, and the walks of a tree recurse once per level
        std::expected<void, ControlError> RequireDepth(size_t depth, StringView path) {
            if (depth > SceneNodePathLimits::kMaxSegments) {
                return BadSnapshot(path, Format("the tree would be deeper than the {} levels a path names", SceneNodePathLimits::kMaxSegments));
            }
            return {};
        }

        /// A member that stands twice would be read once, and the other one silently lost
        std::expected<void, ControlError> RequireSingleMembers(JsonView entry, StringView path) {
            HashSet<String> seen;
            for (const JsonMember& member : entry.Members()) {
                String key;
                member.key.ReadText(key);
                if (!seen.insert(key).second) {
                    return BadSnapshot(MemberPath(path, key), "the member stands twice");
                }
            }
            return {};
        }

        /// A node below the target of a put, with its entry as the node is now
        struct LiveNode {
            SceneNode* node = nullptr;
            JsonView entry;
        };

        /// The authored nodes below the target of a put, and which of them the snapshot names: an entry that is skipped as unchanged takes its id too
        class PutSubtree {
        public:
            PutSubtree(const SceneNode& target, bool isRoot) : _target(isRoot ? 0 : target.GetRuntimeId()) {}

            /// Notes the authored nodes below @p node, whose entry now is @p entry; false when the entry does not hold one for each
            [[nodiscard]] bool Collect(const SceneNode& node, JsonView entry) {
                const JsonView entries = entry.Find(kChildrenElementName).value_or(JsonView());
                auto next = entries.Items().begin();
                size_t count = 0;
                for (const auto& child : node.GetChildren()) {
                    if (child->IsGenerated()) {
                        continue;
                    }
                    if (count == entries.Size()) {
                        return false;
                    }
                    const JsonView below = *next;
                    _below[child->GetRuntimeId()] = {child.Get(), below};
                    if (!Collect(*child, below)) {
                        return false;
                    }
                    ++next;
                    ++count;
                }
                return count == entries.Size();
            }

            /// Takes the ids of the entries below @p entry; its own is the caller's
            std::expected<void, ControlError> Claim(JsonView entry, StringView path) {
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
                        const auto claimed = static_cast<uint64_t>(*id);
                        if (claimed == _target) {
                            return BadSnapshot(MemberPath(childPath, kIdKey), "the node the put is of cannot stand below itself");
                        }
                        if (_below.find(claimed) == _below.end()) {
                            return std::unexpected(MakeControlError(SceneControlErrors::kNodeNotFound, Format("{}: no authored node of the subtree has the id {}", StringView(childPath), *id)));
                        }
                        if (!_claimed.insert(claimed).second) {
                            return BadSnapshot(MemberPath(childPath, kIdKey), "the id stands in the snapshot twice");
                        }
                    }
                    if (const auto below = Claim(child, childPath); !below) {
                        return below;
                    }
                }
                return {};
            }

            /// The node of an id that Claim() has taken
            [[nodiscard]] const LiveNode& Get(uint64_t id) const {
                return _below.find(id)->second;
            }

            [[nodiscard]] bool IsClaimed(const SceneNode& node) const {
                return _claimed.find(node.GetRuntimeId()) != _claimed.end();
            }

            /// Appends @p node, which the put takes out, and the authored nodes below it that no entry moves elsewhere
            void AppendLeaving(SceneNode& node, Vector<IntrusivePtr<SceneNode>>& leaving) const {
                leaving.emplace_back(&node);
                for (const auto& child : node.GetChildren()) {
                    if (!child->IsGenerated() && !IsClaimed(*child)) {
                        AppendLeaving(*child, leaving);
                    }
                }
            }

        private:
            uint64_t _target;  // 0 for the root, which no entry below can name
            HashMap<uint64_t, LiveNode> _below;
            HashSet<uint64_t> _claimed;
        };

        /// The findings of the entries that are loaded anew, so that one refusal names them all
        class LoadFaults {
        public:
            /// Keeps a `bad_snapshot`, so that the loading goes on and the answer names the faults of what comes after it too; false for a refusal that
            /// ends the call at once
            [[nodiscard]] bool Keep(const ControlError& error) {
                if (error.code != SceneControlErrors::kBadSnapshot) {
                    return false;
                }
                if (_faults.size() < kMaxFaultyEntries) {
                    _faults.push_back(error.message);
                } else {
                    ++_moreFaulty;
                }
                return true;
            }

            [[nodiscard]] std::expected<void, ControlError> Require() const {
                if (_faults.empty()) {
                    return {};
                }
                String message = _faults.front();
                for (size_t i = 1; i < _faults.size(); ++i) {
                    message += Format(" | {}", _faults[i]);
                }
                if (_moreFaulty > 0) {
                    message += Format(" | and more in {} other places", _moreFaulty);
                }
                return std::unexpected(MakeControlError(SceneControlErrors::kBadSnapshot, std::move(message)));
            }

        private:
            Vector<String> _faults;
            size_t _moreFaulty = 0;
        };

        std::expected<String, ControlError> ReadComponentType(JsonView entry, StringView path) {
            String type;
            if (const Optional<JsonView> member = entry.Find(kTypeKey); !member || !member->ReadText(type)) {
                return BadSnapshot(path, "a component entry is an object with its 'type'");
            }
            return type;
        }

        std::expected<const ClassMeta*, ControlError> RequireComponentClass(StringView type, StringView path) {
            const ClassMeta* const meta = AbstractFactory<IComponent>::GetInstance().FindMeta(type);
            if (meta == nullptr) {
                return UnknownType(path, "component", type);
            }
            return meta;
        }

        /// Asks a new object of the class: the answer is the class's, not the object's
        bool AllowsSeveral(const ClassMeta& meta) {
            const IntrusivePtr<IComponent> component = AbstractFactory<IComponent>::GetInstance().Create(meta);
            return component && component->AllowsSeveral();
        }

        String IdentityOf(JsonView entry) {
            String identity;
            if (const Optional<JsonView> member = entry.Find(kIdentityKey)) {
                member->ReadText(identity);
            }
            return identity;
        }

        /// A component entry given for a node that is in the scene, and the component of the node it stands for
        struct GivenComponent {
            JsonView entry;
            String type;
            const ClassMeta* meta = nullptr;  ///< only of a type the node does not hold
            bool several = false;
            Optional<size_t> place;  ///< among the components of the node; empty for a new one
        };

        /**
         * @brief Gives the entries of the types that allow several their components: each takes a free one of its identity, past the places taken by the entries
         * before it when there is one there; an entry left over takes a free one between the places of its neighbours, so that a changed identity is a write of
         * a field and never a change of the order
         */
        void MatchSeveral(const SceneNode& node, Span<const JsonView> live, Span<GivenComponent> given) {
            const auto& components = node.GetComponents();
            SmallVector<bool, 8> taken(components.size(), false);
            for (const GivenComponent& entry : given) {
                if (entry.place) {
                    taken[*entry.place] = true;
                }
            }
            const auto isFree = [&components, &taken](size_t place, const GivenComponent& entry) { return !taken[place] && components[place]->GetTypeMeta().typeName == StringView(entry.type); };
            size_t next = 0;
            for (GivenComponent& entry : given) {
                if (entry.several) {
                    const String identity = IdentityOf(entry.entry);
                    for (size_t i = 0; i < components.size(); ++i) {
                        // From `next` on, then round to the places before it
                        const size_t place = (next + i) % components.size();
                        if (isFree(place, entry) && IdentityOf(live[place]) == identity) {
                            entry.place = place;
                            taken[place] = true;
                            break;
                        }
                    }
                }
                if (entry.place) {
                    next = eastl::max(next, *entry.place + 1);
                }
            }
            // `ends[i]`: the first place taken by the entries behind the i-th
            SmallVector<size_t, 8> ends(given.size(), components.size());
            for (size_t i = given.size(), end = components.size(); i > 0; --i) {
                ends[i - 1] = end;
                end = given[i - 1].place ? eastl::min(end, *given[i - 1].place) : end;
            }
            size_t from = 0;
            for (size_t i = 0; i < given.size(); ++i) {
                GivenComponent& entry = given[i];
                for (size_t place = from; !entry.place && entry.several && place < ends[i]; ++place) {
                    if (isFree(place, entry)) {
                        entry.place = place;
                        taken[place] = true;
                    }
                }
                if (entry.place) {
                    from = eastl::max(from, *entry.place + 1);
                }
            }
        }

        /// The `components` list of a node that is made anew, loaded into @p components; a faulty entry goes to @p faults
        std::expected<void, ControlError> PlanNewComponents(JsonView given, StringView path, PoolNameMode names, LoadFaults& faults, Vector<IntrusivePtr<IComponent>>& components) {
            if (!given.IsArray()) {
                return BadSnapshot(MemberPath(path, kComponentsElementName), "the components are an array");
            }
            HashSet<const ClassMeta*> held;
            size_t index = 0;
            for (const JsonView entry : given.Items()) {
                const String entryPath = ItemPath(path, kComponentsElementName, index++);
                const auto type = ReadComponentType(entry, entryPath);
                if (!type) {
                    return std::unexpected(type.error());
                }
                const auto meta = RequireComponentClass(*type, entryPath);
                if (!meta) {
                    return std::unexpected(meta.error());
                }
                if (!held.insert(*meta).second && !AllowsSeveral(**meta)) {
                    return std::unexpected(MakeControlError(SceneControlErrors::kComponentExists, Format("{}: the node holds a '{}' already", StringView(entryPath), (*meta)->typeName)));
                }
                auto component = LoadNewComponent(**meta, entry, entryPath, names);
                if (component) {
                    components.push_back(eastl::move(*component));
                } else if (!faults.Keep(component.error())) {
                    return std::unexpected(component.error());
                }
            }
            return {};
        }

        class NodePlanner {
        public:
            NodePlanner(const PutSubtree& subtree, PoolNameMode names, ScenePutPlan& plan) : _subtree(subtree), _names(names), _plan(plan) {}

            /// @p depth is the number of segments of the path of @p node after the put
            std::expected<void, ControlError> PlanNode(SceneNode& node, bool isRoot, JsonView live, JsonView given, const String& path, size_t depth) {
                // A tree a file loaded too deep stays, until a put takes a node of it deeper
                const bool deeper = depth > DepthOf(node);
                if (JsonEquals(live, given)) {
                    return deeper ? RequireStayingDepth(node, depth, true, path) : std::expected<void, ControlError>{};
                }
                if (const auto single = RequireSingleMembers(given, path); !single) {
                    return single;
                }
                if (deeper) {
                    if (const auto fits = RequireDeeperNode(node, given, path, depth); !fits) {
                        return fits;
                    }
                }
                NodePut put{&node, {}, {}};
                for (const JsonMember& member : given.Members()) {
                    String key;
                    member.key.ReadText(key);
                    const String memberPath = MemberPath(path, key);
                    const StringView name = key;
                    if (name == kIdKey) {
                        continue;
                    }
                    if (isRoot && name != kChildrenElementName) {
                        return BadSnapshot(memberPath, "the entry of the scene root holds 'children' alone");
                    }
                    std::expected<void, ControlError> planned;
                    if (name == kChildrenElementName) {
                        planned = PlanChildren(node, member.value, path, depth);
                    } else if (name == kComponentsElementName) {
                        planned = PlanComponents(node, live, member.value, path);
                    } else if (name == kNameKey) {
                        planned = PlanName(node, member.value, memberPath, put);
                    } else if (name == kLayerKey) {
                        planned = PlanLayer(node, member.value, memberPath, put);
                    } else {
                        planned = RequireUnchanged(node, live, name, member.value, memberPath);
                    }
                    if (!planned && !_faults.Keep(planned.error())) {
                        return planned;
                    }
                }
                if (put.name || put.layer) {
                    _plan.nodes.push_back(put);
                }
                return {};
            }

            /// The one `bad_snapshot` of every fault Keep() held back
            [[nodiscard]] std::expected<void, ControlError> RequireLoaded() const {
                return _faults.Require();
            }

        private:
            /// The depth limit for @p node, which ends up @p depth levels down, deeper than now, and for what it keeps below it
            std::expected<void, ControlError> RequireDeeperNode(const SceneNode& node, JsonView given, StringView path, size_t depth) const {
                if (const auto fits = RequireDepth(depth, path); !fits) {
                    return fits;
                }
                const bool listed = given.Find(kChildrenElementName).has_value();
                for (const auto& child : node.GetChildren()) {
                    // Under a list that is there the authored children are the entries' own business
                    if (listed ? !child->IsGenerated() : _subtree.IsClaimed(*child)) {
                        continue;
                    }
                    if (const auto fits = RequireStayingDepth(*child, depth + 1, child->IsGenerated(), path); !fits) {
                        return fits;
                    }
                }
                return {};
            }

            /// The depth limit for @p node and what stays below it: all of it, or what no entry moves elsewhere
            std::expected<void, ControlError> RequireStayingDepth(const SceneNode& node, size_t depth, bool allStay, StringView path) const {
                if (const auto fits = RequireDepth(depth, path); !fits) {
                    return fits;
                }
                for (const auto& child : node.GetChildren()) {
                    if (allStay || !_subtree.IsClaimed(*child)) {
                        if (const auto fits = RequireStayingDepth(*child, depth + 1, allStay, path); !fits) {
                            return fits;
                        }
                    }
                }
                return {};
            }

            /// What a client calls a node; empty under SkipUnknown, which checks the name and takes none
            std::expected<Optional<PoolString>, ControlError> TakeNodeName(StringView name, StringView path) const {
                if (const auto fits = CheckClientNodeName(name); !fits) {
                    return BadSnapshot(path, Format("a name {}", StringView(fits.error())));
                }
                if (_names == PoolNameMode::SkipUnknown) {
                    return Optional<PoolString>{};
                }
                const auto pooled = RequireClientName(name, _names == PoolNameMode::Intern);
                if (!pooled) {
                    return std::unexpected(pooled.error());
                }
                return Optional<PoolString>{*pooled};
            }

            std::expected<void, ControlError> PlanName(const SceneNode& node, JsonView value, StringView path, NodePut& put) const {
                String name;
                if (!value.ReadText(name)) {
                    return BadSnapshot(path, "a name is a string");
                }
                if (StringView(name) == node.GetName().ToStringView()) {
                    return {};
                }
                const auto taken = TakeNodeName(name, path);
                if (!taken) {
                    return std::unexpected(taken.error());
                }
                put.name = *taken;
                return {};
            }

            static std::expected<int32_t, ControlError> ReadLayer(JsonView value, StringView path) {
                const Optional<int64_t> layer = value.AsInt64();
                if (!layer || *layer < std::numeric_limits<int32_t>::min() || *layer > std::numeric_limits<int32_t>::max()) {
                    return BadSnapshot(path, "a layer is an integer of 32 bits");
                }
                return static_cast<int32_t>(*layer);
            }

            static std::expected<void, ControlError> PlanLayer(const SceneNode& node, JsonView value, StringView path, NodePut& put) {
                const auto layer = ReadLayer(value, path);
                if (!layer) {
                    return std::unexpected(layer.error());
                }
                if (*layer != node.GetLayer()) {
                    put.layer = *layer;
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

            /// The `children` list @p given of @p node, which is in the scene or is made by the put
            std::expected<void, ControlError> PlanChildren(SceneNode& node, JsonView given, StringView path, size_t depth) {
                if (!given.IsArray()) {
                    return BadSnapshot(MemberPath(path, kChildrenElementName), "the children are an array");
                }
                // Its place is taken ahead of the lists below: the order they are applied in
                const size_t slot = _plan.childLists.size();
                _plan.childLists.push_back({IntrusivePtr<SceneNode>(&node), {}});
                Vector<PlacedNode> children;
                size_t index = 0;
                for (const JsonView entry : given.Items()) {
                    const String childPath = ItemPath(path, kChildrenElementName, index++);
                    if (const Optional<JsonView> id = entry.Find(kIdKey)) {
                        const LiveNode& named = _subtree.Get(static_cast<uint64_t>(id->AsInt64().value_or(0)));
                        if (const auto planned = PlanNode(*named.node, false, named.entry, entry, childPath, depth + 1); !planned) {
                            return planned;
                        }
                        children.push_back({IntrusivePtr<SceneNode>(named.node), false, {}});
                    } else {
                        auto made = PlanNewNode(entry, childPath, depth + 1);
                        if (!made) {
                            return std::unexpected(made.error());
                        }
                        children.push_back(eastl::move(*made));
                    }
                }
                size_t kept = 0;
                bool asNow = true;
                for (const auto& child : node.GetChildren()) {
                    if (child->IsGenerated()) {
                        continue;
                    }
                    asNow = asNow && kept < children.size() && children[kept].node == child;
                    ++kept;
                    if (!_subtree.IsClaimed(*child)) {
                        _plan.removed.push_back(child);
                    }
                }
                if (asNow && kept == children.size()) {
                    _plan.childLists.erase(_plan.childLists.begin() + static_cast<ptrdiff_t>(slot));
                } else {
                    _plan.childLists[slot].children = eastl::move(children);
                }
                return {};
            }

            std::expected<PlacedNode, ControlError> PlanNewNode(JsonView entry, const String& path, size_t depth) {
                if (const auto fits = RequireDepth(depth, path); !fits) {
                    return std::unexpected(fits.error());
                }
                if (const auto single = RequireSingleMembers(entry, path); !single) {
                    return std::unexpected(single.error());
                }
                const auto meta = ReadNodeClass(entry, path);
                if (!meta) {
                    return std::unexpected(meta.error());
                }
                if (const Optional<JsonView> source = entry.Find(kNodeSourceAttribute); source && !source->TextEquals("")) {
                    return ReadOnly(MemberPath(path, kNodeSourceAttribute), "a new node takes no source");
                }
                auto node = LoadNewNode(**meta, entry, path, _names);
                if (!node) {
                    return std::unexpected(node.error());
                }
                const Optional<JsonView> name = entry.Find(kNameKey);
                String text;
                if (!name || !name->ReadText(text)) {
                    return BadSnapshot(MemberPath(path, kNameKey), "a new node has a name, a string");
                }
                const auto taken = TakeNodeName(text, MemberPath(path, kNameKey));
                if (!taken) {
                    return std::unexpected(taken.error());
                }
                if (*taken) {
                    (*node)->SetName(**taken);
                }
                if (const Optional<JsonView> member = entry.Find(kLayerKey)) {
                    const auto layer = ReadLayer(*member, MemberPath(path, kLayerKey));
                    if (!layer) {
                        return std::unexpected(layer.error());
                    }
                    (*node)->SetLayer(*layer);
                }
                PlacedNode placed{eastl::move(*node), true, {}};
                _plan.added.push_back(placed.node->GetRuntimeId());
                if (const Optional<JsonView> components = entry.Find(kComponentsElementName)) {
                    if (const auto planned = PlanNewComponents(*components, path, _names, _faults, placed.components); !planned) {
                        return std::unexpected(planned.error());
                    }
                }
                if (const Optional<JsonView> children = entry.Find(kChildrenElementName)) {
                    if (const auto planned = PlanChildren(*placed.node, *children, path, depth); !planned) {
                        return std::unexpected(planned.error());
                    }
                }
                return placed;
            }

            /// The class the entry of a new node asks for, looked up and never interned
            static std::expected<const ClassMeta*, ControlError> ReadNodeClass(JsonView entry, StringView path) {
                String type(SceneNode::GetStaticTypeName().data(), SceneNode::GetStaticTypeName().size());
                if (const Optional<JsonView> member = entry.Find(kTypeKey); member && !member->ReadText(type)) {
                    return BadSnapshot(MemberPath(path, kTypeKey), "the member is a string");
                }
                const ClassMeta* const meta = AbstractFactory<SceneNode>::GetInstance().FindMeta(StringView(type));
                if (meta == nullptr) {
                    return UnknownType(MemberPath(path, kTypeKey), "node", type);
                }
                return meta;
            }

            /// The `components` list of a node that is in the scene: components match by type, those of a type that allows several by their identity, the rest by
            /// their order among those of the type
            std::expected<void, ControlError> PlanComponents(SceneNode& node, JsonView live, JsonView given, StringView path) {
                if (!given.IsArray()) {
                    return BadSnapshot(MemberPath(path, kComponentsElementName), "the components are an array");
                }
                const auto& components = node.GetComponents();
                SmallVector<JsonView, 8> entries;
                for (const JsonView entry : live.Find(kComponentsElementName).value_or(JsonView()).Items()) {
                    entries.push_back(entry);
                }
                if (entries.size() != components.size()) {
                    return std::unexpected(MakeControlError(ControlErrors::kInternalError, "a node did not save an entry for each of its components"));
                }
                Vector<GivenComponent> matched;
                if (const auto read = ReadGivenComponents(node, given, path, matched); !read) {
                    return read;
                }
                MatchSeveral(node, {entries.data(), entries.size()}, {matched.data(), matched.size()});
                ComponentListPut change{IntrusivePtr<SceneNode>(&node), {}, {}};
                SmallVector<bool, 8> kept(components.size(), false);
                size_t next = 0;  // no component ahead of this place may be matched any more
                for (size_t index = 0; index < matched.size(); ++index) {
                    const GivenComponent& component = matched[index];
                    const String entryPath = ItemPath(path, kComponentsElementName, index);
                    if (component.place) {
                        const size_t place = *component.place;
                        if (place < next) {
                            return BadSnapshot(MemberPath(path, kComponentsElementName), kOrderReason);
                        }
                        next = place + 1;
                        kept[place] = true;
                        if (!JsonEquals(entries[place], component.entry)) {
                            if (const auto planned = PlanComponentPut(*components[place], entries[place], component.entry, entryPath, _names, _plan.components);
                                !planned && !_faults.Keep(planned.error())) {
                                return planned;
                            }
                        }
                        continue;
                    }
                    const ClassMeta* meta = component.meta;
                    if (meta == nullptr) {
                        const auto found = RequireComponentClass(component.type, entryPath);
                        if (!found) {
                            return std::unexpected(found.error());
                        }
                        meta = *found;
                    }
                    auto loaded = LoadNewComponent(*meta, component.entry, entryPath, _names);
                    if (loaded) {
                        change.added.push_back({eastl::move(*loaded), index});
                    } else if (!_faults.Keep(loaded.error())) {
                        return std::unexpected(loaded.error());
                    }
                }
                for (size_t i = 0; i < components.size(); ++i) {
                    if (kept[i]) {
                        continue;
                    }
                    if (!components[i]->AllowsSeveral() && CountOfType(node, components[i]->GetTypeMeta().typeName) > 1) {
                        return BadSnapshot(MemberPath(path, kComponentsElementName), kCountReason);
                    }
                    change.removed.push_back(components[i]);
                }
                if (!change.removed.empty() || !change.added.empty()) {
                    _plan.componentLists.push_back(eastl::move(change));
                }
                return {};
            }

            static size_t CountOfType(const SceneNode& node, StringView type) {
                const auto& components = node.GetComponents();
                return static_cast<size_t>(eastl::count_if(components.begin(), components.end(), [type](const auto& component) { return component->GetTypeMeta().typeName == type; }));
            }

            /// The place among the components of @p node of the @p occurrence-th one of @p type
            static Optional<size_t> PlaceOfType(const SceneNode& node, StringView type, size_t occurrence) {
                const auto& components = node.GetComponents();
                for (size_t place = 0, seen = 0; place < components.size(); ++place) {
                    if (components[place]->GetTypeMeta().typeName == type && seen++ == occurrence) {
                        return place;
                    }
                }
                return {};
            }

            /// The entries of @p given with their types, those of a type that allows one already matched; refused is a second entry of such a type
            static std::expected<void, ControlError> ReadGivenComponents(const SceneNode& node, JsonView given, StringView path, Vector<GivenComponent>& matched) {
                SmallVector<String, 8> single;  // the types of the entries so far that allow one
                for (const JsonView entry : given.Items()) {
                    const String entryPath = ItemPath(path, kComponentsElementName, matched.size());
                    auto type = ReadComponentType(entry, entryPath);
                    if (!type) {
                        return std::unexpected(type.error());
                    }
                    GivenComponent component{entry, eastl::move(*type), nullptr, false, {}};
                    if (const Optional<size_t> first = PlaceOfType(node, component.type, 0)) {
                        component.several = node.GetComponents()[*first]->AllowsSeveral();
                    } else {
                        const auto found = RequireComponentClass(component.type, entryPath);
                        if (!found) {
                            return std::unexpected(found.error());
                        }
                        component.meta = *found;
                        component.several = AllowsSeveral(**found);
                    }
                    if (!component.several) {
                        const size_t held = CountOfType(node, component.type);
                        const auto occurrence = static_cast<size_t>(eastl::count(single.begin(), single.end(), component.type));
                        // Ahead of the next entry, so a list of any length is refused after a few
                        if (occurrence >= eastl::max(held, size_t{1})) {
                            if (held > 1) {
                                return BadSnapshot(entryPath, kCountReason);
                            }
                            return std::unexpected(
                                MakeControlError(SceneControlErrors::kComponentExists, Format("{}: the node holds a '{}' already", StringView(entryPath), ShownClientText(component.type))));
                        }
                        single.push_back(component.type);
                        component.place = PlaceOfType(node, component.type, occurrence);
                    }
                    matched.push_back(eastl::move(component));
                }
                return {};
            }

            const PutSubtree& _subtree;
            PoolNameMode _names;
            ScenePutPlan& _plan;
            LoadFaults _faults;
        };

    }  // namespace

    std::expected<ScenePutPlan, ControlError> PlanScenePut(SceneNode& target, bool isRoot, JsonView live, JsonView given, PoolNameMode names) {
        PutSubtree subtree(target, isRoot);
        if (!subtree.Collect(target, live)) {
            return std::unexpected(MakeControlError(ControlErrors::kInternalError, "the snapshot of the node does not hold an entry for each of its nodes"));
        }
        if (const auto claimed = subtree.Claim(given, {}); !claimed) {
            return std::unexpected(claimed.error());
        }
        ScenePutPlan plan;
        NodePlanner planner(subtree, names, plan);
        if (const auto planned = planner.PlanNode(target, isRoot, live, given, {}, DepthOf(target)); !planned) {
            return std::unexpected(planned.error());
        }
        if (const auto loaded = planner.RequireLoaded(); !loaded) {
            return std::unexpected(loaded.error());
        }
        for (const IntrusivePtr<SceneNode>& node : plan.removed) {
            subtree.AppendLeaving(*node, plan.leaving);
        }
        return plan;
    }

    std::expected<Vector<IntrusivePtr<IComponent>>, ControlError> LoadNewNodeComponents(JsonView entries, PoolNameMode names) {
        LoadFaults faults;
        Vector<IntrusivePtr<IComponent>> components;
        if (const auto planned = PlanNewComponents(entries, {}, names, faults, components); !planned) {
            return std::unexpected(planned.error());
        }
        if (const auto loaded = faults.Require(); !loaded) {
            return std::unexpected(loaded.error());
        }
        return components;
    }

    bool InsertNewNode(Scene& scene, SceneEditHistory& history, PlacedNode& placed, SceneNode& parent, size_t at) {
        for (IntrusivePtr<IComponent>& component : placed.components) {
            component->Initialize();
            if (!placed.node->AppendLoadedComponent(eastl::move(component))) {
                return false;
            }
        }
        return scene.InsertNode(placed.node, &parent, at) && history.RecordAddedNode(scene, *placed.node);
    }

}  // namespace BECore
