#include "ItemStateRun.h"

#include <BECore/Animation/Lerp.h>
#include <BECore/Board/ItemFaceComponent.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <EASTL/algorithm.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr char kNodePathSeparator = '/';
        /// The fields of a SpriteRendererComponent that ItemFaceComponent writes
        constexpr Array<StringView, 3> kFaceSpriteFields{"spriteId", "texturePath", "srcRect"};
        /// Authored data of a prefab: its names may be interned
        constexpr SetOptions kWriteOptions{.allowInterning = true};

        /// The node the child names of @p path lead to from @p root, null when there is none
        SceneNode* FindByPath(SceneNode& root, StringView path) {
            SceneNode* node = &root;
            while (node != nullptr && !path.empty()) {
                const size_t end = path.find(kNodePathSeparator);
                const StringView name = path.substr(0, end);
                path = end == StringView::npos ? StringView{} : path.substr(end + 1);
                SceneNode* found = nullptr;
                for (const auto& child : node->GetChildren()) {
                    if (child->GetName().ToStringView() == name) {
                        found = child.Get();
                        break;
                    }
                }
                node = found;
            }
            return node;
        }

        /// Whether the property at @p path of the component @p type of @p node is one the face of the item writes
        bool IsOfTheFace(const SceneNode& node, PoolString type, StringView path) {
            return type.ToStringView() == SpriteRendererComponent::GetStaticTypeName() && node.GetComponent<ItemFaceComponent>() &&
                   eastl::find(kFaceSpriteFields.begin(), kFaceSpriteFields.end(), path.substr(0, path.find('.'))) != kFaceSpriteFields.end();
        }

        IntrusivePtr<IComponent> FindComponent(const SceneNode& node, PoolString type) {
            for (const auto& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName == type.ToStringView()) {
                    return component;
                }
            }
            return {};
        }

        bool IsSameColor(const Color& a, const Color& b) {
            return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
        }

        float FiniteOr(float value, float fallback) {
            return std::isfinite(value) ? value : fallback;
        }

        /// @p text as a value of the kind @p like holds; empty when it is none
        Optional<PropertyValue> ParseAs(const PropertyValue& like, const String& text) {
            return std::visit(
                [&text](const auto& held) -> Optional<PropertyValue> {
                    using T = std::remove_cvref_t<decltype(held)>;
                    if constexpr (std::is_same_v<T, String>) {
                        return PropertyValue(text);
                    } else {
                        T parsed{};
                        if (StrictText::Parse(StringView(text.data(), text.size()), parsed) != StrictText::Status::Ok) {
                            return std::nullopt;
                        }
                        return PropertyValue(parsed);
                    }
                },
                like);
        }

        bool IsNumber(const PropertyValue& value) {
            return !std::holds_alternative<bool>(value) && !std::holds_alternative<String>(value);
        }

        double NumberOf(const PropertyValue& value) {
            return std::visit(
                [](const auto& held) -> double {
                    if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(held)>>) {
                        return static_cast<double>(held);
                    } else {
                        return 0.0;
                    }
                },
                value);
        }

        /// @p number in the kind of number @p like holds, a whole one rounded
        PropertyValue NumberLike(const PropertyValue& like, double number) {
            if (std::holds_alternative<int64_t>(like)) {
                return PropertyValue(static_cast<int64_t>(std::llround(number)));
            }
            if (std::holds_alternative<uint64_t>(like)) {
                return PropertyValue(static_cast<uint64_t>(std::llround(eastl::max(number, 0.0))));
            }
            return PropertyValue(number);
        }

    }  // namespace

    ItemStatePlan::ItemStatePlan(SceneNode& root, const ItemStatesComponent& data, PoolString prefab) {
        for (const PoolString path : data.GetHiddenNodes()) {
            if (FindByPath(root, path.ToStringView()) == nullptr) {
                LOG_ERROR("Item prefab '{}': hidden: no node '{}', it is left out", prefab.CStr(), path.CStr());
            } else if (!FindTarget(path, {}, {})) {
                _targets.push_back({.node = path, .visibleAtRest = false});
            }
        }
        for (const ItemState& source : data.GetStates()) {
            State& state = _states.emplace_back();
            state.name = source.name;
            state.duration = eastl::max(FiniteOr(source.duration, 0.0f), 0.0f);
            state.ease = source.ease;
            state.offset = {FiniteOr(source.offsetX, 0.0f), FiniteOr(source.offsetY, 0.0f), FiniteOr(source.offsetZ, 0.0f)};
            state.scale = FiniteOr(source.scale, 1.0f);
            for (size_t i = 0; i < source.set.size(); ++i) {
                const ItemStateOverride& entry = source.set[i];
                String problem;
                AddOverride(root, entry, state, problem);
                if (!problem.empty()) {
                    LOG_ERROR("Item prefab '{}': state '{}', override {} (node '{}', component '{}', property '{}'): {}, it is left out", prefab.CStr(), source.name.CStr(), i, entry.node.CStr(),
                              entry.component.CStr(), entry.property.CStr(), problem);
                }
            }
        }
    }

    bool ItemStatePlan::HasState(PoolString name) const {
        return eastl::any_of(_states.begin(), _states.end(), [name](const State& state) { return state.name == name; });
    }

    Optional<uint32_t> ItemStatePlan::FindTarget(PoolString node, PoolString component, PoolString property) const {
        for (uint32_t i = 0; i < _targets.size(); ++i) {
            if (_targets[i].node == node && _targets[i].component == component && _targets[i].property == property) {
                return i;
            }
        }
        return std::nullopt;
    }

    void ItemStatePlan::AddOverride(SceneNode& root, const ItemStateOverride& data, State& state, String& problem) {
        SceneNode* const node = FindByPath(root, data.node.ToStringView());
        if (node == nullptr) {
            problem = "no such node";
            return;
        }
        Target target{.node = data.node, .component = data.component, .property = data.property};
        Value to;
        if (data.component.Empty()) {
            bool visible = false;
            if (!data.property.Empty()) {
                problem = "a property needs a component";
                return;
            }
            if (StrictText::ParseBool(StringView(data.value.data(), data.value.size()), visible) != StrictText::Status::Ok) {
                problem = Format("'{}' is not 'true' or 'false'", data.value);
                return;
            }
            to.plain = PropertyValue(visible);
        } else {
            if (node == &root && data.component.ToStringView() == TransformComponent::GetStaticTypeName()) {
                problem = "the transform of the root is the board's";
                return;
            }
            const IntrusivePtr<IComponent> component = FindComponent(*node, data.component);
            if (!component) {
                problem = "the node has no such component";
                return;
            }
            if (IsOfTheFace(*node, data.component, data.property.ToStringView())) {
                problem = "the sprite of a face is the board's";
                return;
            }
            const TypedRef object = TypedRef::Of(*component);
            if (!object) {
                problem = "the type of the component is not registered";
                return;
            }
            if (auto color = CompileProperty<Color>(*object.type, data.property.ToStringView())) {
                const Optional<Color> parsed = Color::ParseColorFromString(StringView(data.value.data(), data.value.size()));
                if (!parsed) {
                    problem = Format("'{}' is not a color 'r,g,b,a'", data.value);
                    return;
                }
                if (const Color authored = color->Get(object.Address()); !color->Set(object.Address(), authored)) {
                    problem = "the property cannot be written";
                    return;
                }
                target.kind = ItemStateTargetKind::Color;
                target.color = *color;
                target.field = String(data.property.ToStringView().substr(0, data.property.ToStringView().find('.')));
                to.color = *parsed;
            } else {
                auto path = ParsePropertyPath(data.property.ToStringView());
                if (!path) {
                    problem = path.error().message;
                    return;
                }
                const auto authored = GetProperty(object, *path);
                if (!authored) {
                    problem = authored.error().message;
                    return;
                }
                const Optional<PropertyValue> parsed = ParseAs(*authored, data.value);
                if (!parsed) {
                    problem = Format("'{}' is not a value of the property", data.value);
                    return;
                }
                // Only a write says whether the field takes the value: its range, the names of an enum
                if (const auto written = SetProperty(object, *path, *parsed, kWriteOptions); !written) {
                    problem = written.error().message;
                    return;
                }
                static_cast<void>(SetProperty(object, *path, *authored, kWriteOptions));
                target.kind = IsNumber(*authored) ? ItemStateTargetKind::Number : ItemStateTargetKind::Switch;
                target.field = path->segments.front().text;
                target.path = eastl::move(*path);
                to.plain = *parsed;
            }
        }
        Optional<uint32_t> index = FindTarget(data.node, data.component, data.property);
        if (!index) {
            index = static_cast<uint32_t>(_targets.size());
            _targets.push_back(eastl::move(target));
        }
        state.changes.push_back({.target = *index, .to = eastl::move(to)});
    }

    ItemStateRun::ItemStateRun(const ItemStatePlan& plan, SceneNode& root) : _plan(&plan) {
        _progress.resize(plan._states.size());
        _bound.resize(plan._targets.size());
        for (size_t i = 0; i < _bound.size(); ++i) {
            const ItemStatePlan::Target& target = plan._targets[i];
            Bound& bound = _bound[i];
            SceneNode* const node = FindByPath(root, target.node.ToStringView());
            if (node == nullptr) {
                continue;
            }
            if (target.kind != ItemStateTargetKind::Visibility) {
                bound.component = FindComponent(*node, target.component);
                if (!bound.component) {
                    continue;
                }
                const TypedRef object = TypedRef::Of(*bound.component);
                if (target.kind == ItemStateTargetKind::Color) {
                    bound.authored.color = target.color.Get(object.Address());
                    bound.color = bound.authored.color;
                } else if (auto authored = GetProperty(object, target.path)) {
                    bound.authored.plain = eastl::move(*authored);
                    bound.number = NumberOf(bound.authored.plain);
                } else {
                    continue;
                }
            }
            bound.node = IntrusivePtr<SceneNode>(node);
        }
    }

    void ItemStateRun::Want(Span<const PoolString> view, Span<const PoolString> marks) {
        for (size_t i = 0; i < _progress.size(); ++i) {
            const ItemStatePlan::State& state = _plan->_states[i];
            Progress& progress = _progress[i];
            progress.wanted = eastl::find(view.begin(), view.end(), state.name) != view.end() || eastl::find(marks.begin(), marks.end(), state.name) != marks.end();
            if (state.duration <= 0.0f) {
                progress.at = progress.Goal();
            }
        }
    }

    void ItemStateRun::Snap() {
        for (Progress& progress : _progress) {
            progress.at = progress.Goal();
        }
    }

    void ItemStateRun::Step(float seconds) {
        for (size_t i = 0; i < _progress.size(); ++i) {
            Progress& progress = _progress[i];
            const float duration = _plan->_states[i].duration;
            const float way = duration > 0.0f ? eastl::max(seconds, 0.0f) / duration : 1.0f;
            progress.at = progress.wanted ? eastl::min(progress.at + way, 1.0f) : eastl::max(progress.at - way, 0.0f);
        }
    }

    bool ItemStateRun::IsSettled() const {
        return eastl::all_of(_progress.begin(), _progress.end(), [](const Progress& progress) { return progress.at == progress.Goal(); });
    }

    void ItemStateRun::Write() {
        for (uint32_t i = 0; i < _bound.size(); ++i) {
            if (_plan->_targets[i].kind != ItemStateTargetKind::Visibility && _bound[i].node) {
                WriteValue(i);
            }
        }
    }

    void ItemStateRun::WriteValue(uint32_t index) {
        const ItemStatePlan::Target& target = _plan->_targets[index];
        Bound& bound = _bound[index];
        double number = NumberOf(bound.authored.plain);
        Color color = bound.authored.color;
        const ItemStatePlan::Value* source = &bound.authored;
        int32_t state = kAuthored;
        for (size_t i = 0; i < _progress.size(); ++i) {
            if (!_progress[i].IsActive()) {
                continue;
            }
            for (const ItemStatePlan::Change& change : _plan->_states[i].changes) {
                if (change.target != index) {
                    continue;
                }
                const float eased = Ease(_plan->_states[i].ease, _progress[i].at);
                number = std::lerp(number, NumberOf(change.to.plain), static_cast<double>(eased));
                color = Lerp(color, change.to.color, eased);
                source = &change.to;
                state = static_cast<int32_t>(i);
            }
        }

        const TypedRef object = TypedRef::Of(*bound.component);
        switch (target.kind) {
            case ItemStateTargetKind::Color:
                if (IsSameColor(color, bound.color)) {
                    return;
                }
                bound.color = color;
                static_cast<void>(target.color.Set(object.Address(), color));
                break;
            case ItemStateTargetKind::Number:
                if (number == bound.number && (state == kAuthored) == (bound.state == kAuthored)) {
                    return;
                }
                bound.number = number;
                bound.state = state;
                // A refused write is that of a value on the way out of the field's range, which an overshooting ease may reach
                static_cast<void>(SetProperty(object, target.path, state == kAuthored ? bound.authored.plain : NumberLike(bound.authored.plain, number), kWriteOptions));
                break;
            case ItemStateTargetKind::Switch:
                if (state == bound.state) {
                    return;
                }
                bound.state = state;
                static_cast<void>(SetProperty(object, target.path, source->plain, kWriteOptions));
                break;
            case ItemStateTargetKind::Visibility:
                return;
        }
        bound.component->OnPropertyWritten(StringView(target.field.data(), target.field.size()));
    }

    void ItemStateRun::Restore() {
        eastl::fill(_progress.begin(), _progress.end(), Progress{});
        Write();
        for (size_t i = 0; i < _bound.size(); ++i) {
            if (_plan->_targets[i].kind == ItemStateTargetKind::Visibility && _bound[i].node) {
                _bound[i].node->SetVisible(_plan->_targets[i].visibleAtRest);
            }
        }
    }

    bool ItemStateRun::IsShown(const SceneNode& node) const {
        bool shown = true;
        for (size_t index = 0; index < _bound.size(); ++index) {
            const ItemStatePlan::Target& target = _plan->_targets[index];
            if (target.kind != ItemStateTargetKind::Visibility || _bound[index].node.Get() != &node) {
                continue;
            }
            bool visible = target.visibleAtRest;
            for (size_t i = 0; i < _progress.size(); ++i) {
                if (!_progress[i].IsActive()) {
                    continue;
                }
                for (const ItemStatePlan::Change& change : _plan->_states[i].changes) {
                    if (change.target == index) {
                        visible = std::get<bool>(change.to.plain);
                    }
                }
            }
            // Two paths may spell one node
            shown = shown && visible;
        }
        return shown;
    }

    ItemPlacement ItemStateRun::ChangePlacement(ItemPlacement placement) const {
        Vec3 offset;
        float scale = 1.0f;
        for (size_t i = 0; i < _progress.size(); ++i) {
            if (_progress[i].at <= 0.0f) {
                continue;
            }
            const ItemStatePlan::State& state = _plan->_states[i];
            const float eased = Ease(state.ease, _progress[i].at);
            offset = offset + state.offset * eased;
            scale *= Lerp(1.0f, state.scale, eased);
        }
        if (offset != Vec3{}) {
            placement.position = placement.position + placement.rotation.Rotate(offset);
        }
        placement.scale = placement.scale * scale;
        return placement;
    }

}  // namespace BECore
