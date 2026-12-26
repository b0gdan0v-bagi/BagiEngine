#include "SceneControlSetPlan.h"

#include <BECore/Control/DegreeTurn.h>
#include <BECore/Math/QuatDegrees.h>
#include <BECore/Reflection/CompiledPath.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/LeafConvert.h>
#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/PropertyPath.h>
#include <BECore/Reflection/StrictText.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/UI/UIBoxMesh.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UILength.h>
#include <BECore/UI/UIValueText.h>
#include <BECore/Utils/AsciiText.h>
#include <cmath>
#include <numbers>

namespace BECore {

    namespace {

        constexpr StringView kElementsMember = "elements";
        constexpr StringView kChildrenMember = "children";
        /// The members of an element whose own members a client may name without them
        constexpr Array<StringView, 2> kElementOwners = {"style", "box"};

        constexpr Array<StringView, 2> kLengthMembers = {"value", "unit"};
        constexpr Array<StringView, SceneSetPlan::kMaxLeaves> kCornerMembers = {"topLeft", "topRight", "bottomRight", "bottomLeft"};
        constexpr Array<StringView, SceneSetPlan::kMaxLeaves> kQuatMembers = {"x", "y", "z", "w"};
        constexpr char kTokenSign = '@';
        constexpr float kDegreesPerRadian = 180.0f / std::numbers::pi_v<float>;
        /// The angles answered are rounded to this many steps of a degree, past which they are what the floats of the quaternion lost
        constexpr float kAngleStepsPerDegree = 1000.0f;

        [[nodiscard]] String MemberPath(const String& path, StringView member) {
            return Format("{}.{}", path, member);
        }

        /// Whether @p component has something at @p path, a value or what holds values
        [[nodiscard]] bool Reaches(IComponent& component, StringView path) {
            const auto read = GetProperty(TypedRef::Of(component), path);
            return read || read.error().code == PropertyErrorCode::not_a_value;
        }

        /// Whether every one of @p members is at @p path and reads as a @p T
        template <typename T>
        [[nodiscard]] bool Reads(IComponent& component, const String& path, Span<const StringView> members) {
            for (const StringView member : members) {
                const auto read = GetProperty(TypedRef::Of(component), MemberPath(path, member));
                if (!read || !std::holds_alternative<T>(*read)) {
                    return false;
                }
            }
            return true;
        }

        /// @p path (`elements[0].x`, `elements[1].children[0].cornerRadius`) with the owner of the member that follows the element, when there is one that has it
        [[nodiscard]] Optional<String> ResolveElementMember(IComponent& component, StringView path) {
            auto parsed = ParsePropertyPath(path);
            if (!parsed) {
                return std::nullopt;
            }
            Vector<PathSegment>& segments = parsed->segments;
            const auto isElement = [&segments](size_t at, StringView list) {
                return at + 1 < segments.size() && segments[at].kind == PathSegmentKind::Field && StringView(segments[at].text) == list && segments[at + 1].kind == PathSegmentKind::Index;
            };
            if (!isElement(0, kElementsMember)) {
                return std::nullopt;
            }
            size_t member = 2;
            while (isElement(member, kChildrenMember)) {
                member += 2;
            }
            if (member >= segments.size()) {
                return std::nullopt;
            }
            segments.insert(segments.begin() + member, PathSegment{PathSegmentKind::Field, {}, 0});
            for (const StringView owner : kElementOwners) {
                segments[member].text = String(owner);
                String candidate = FormatPropertyPath(segments, segments.size());
                if (Reaches(component, candidate)) {
                    return candidate;
                }
            }
            return std::nullopt;
        }

        /// The whole value at @p path, told by the members it has; Leaf for a struct of another kind
        [[nodiscard]] SceneSetShape ProbeShape(IComponent& component, const String& path) {
            // By the type: `Vec4` has the same members
            if (AccessValue(TypedRef::Of(component), path, FieldTypeId::Of<Quat>(), false, [](void*) {})) {
                return SceneSetShape::Turn;
            }
            const Span<const StringView> length(kLengthMembers.data(), kLengthMembers.size());
            if (Reads<double>(component, path, length.first(1)) && Reads<String>(component, path, length.last(1))) {
                return SceneSetShape::Length;
            }
            if (Reads<double>(component, path, kCornerMembers)) {
                return SceneSetShape::Corners;
            }
            if (Reads<uint64_t>(component, path, MathMemberNames(MathType::Color))) {
                return SceneSetShape::Color;
            }
            return SceneSetShape::Leaf;
        }

        std::unexpected<PropertyError> Refuse(const SceneSetPlan& plan, StringView reason) {
            return std::unexpected(PropertyError{PropertyErrorCode::type_mismatch, Format("path '{}': {}", plan.path, reason)});
        }

        std::expected<void, PropertyError> PlanLength(SceneSetPlan& plan, const PropertyValue& value) {
            constexpr StringView kForms = "a length takes a number of UI units or a text \"240\", \"240px\" or \"90%\"";
            PropertyValue number = value;
            UIUnit unit = UIUnit::Pixels;
            if (const String* text = std::get_if<String>(&value)) {
                const Optional<UILength> length = UIText::ParseLength(StringView(*text));
                if (!length) {
                    return Refuse(plan, kForms);
                }
                number.emplace<double>(length->value);
                unit = length->unit;
            } else if (std::holds_alternative<bool>(value)) {
                return Refuse(plan, kForms);
            }
            // The number goes first: it is the one a write can refuse
            plan.leaves.push_back({MemberPath(plan.path, kLengthMembers[0]), std::move(number)});
            plan.leaves.push_back({MemberPath(plan.path, kLengthMembers[1]), PropertyValue(std::in_place_type<uint64_t>, static_cast<uint64_t>(unit))});
            return {};
        }

        std::expected<void, PropertyError> PlanColor(SceneSetPlan& plan, const PropertyValue& value) {
            constexpr StringView kForms = "a colour takes a text \"#RRGGBB\", \"#RRGGBBAA\" or \"r,g,b,a\"";
            const String* text = std::get_if<String>(&value);
            if (text == nullptr) {
                return Refuse(plan, kForms);
            }
            const StringView given = AsciiText::TrimBlanks(StringView(*text));
            if (!given.empty() && given.front() == kTokenSign) {
                return Refuse(plan, "a theme token '@name' is not taken here: give the element that holds it to scene_put");
            }
            const Optional<Color> color = UIText::ParseColor(given);
            if (!color) {
                return Refuse(plan, kForms);
            }
            const Array<unsigned char, SceneSetPlan::kMaxLeaves> channels = {color->r, color->g, color->b, color->a};
            const Span<const StringView> names = MathMemberNames(MathType::Color);
            for (size_t i = 0; i < channels.size(); ++i) {
                plan.leaves.push_back({MemberPath(plan.path, names[i]), PropertyValue(std::in_place_type<uint64_t>, channels[i])});
            }
            return {};
        }

        std::expected<void, PropertyError> PlanCorners(SceneSetPlan& plan, const PropertyValue& value) {
            constexpr StringView kForms = "corner radii take a number or a text \"12\" or \"topLeft,topRight,bottomRight,bottomLeft\"";
            Array<PropertyValue, SceneSetPlan::kMaxLeaves> radii = {value, value, value, value};
            if (const String* text = std::get_if<String>(&value)) {
                const Optional<UICorners> corners = UIText::ParseCorners(StringView(*text));
                if (!corners) {
                    return Refuse(plan, kForms);
                }
                radii = {double{corners->topLeft}, double{corners->topRight}, double{corners->bottomRight}, double{corners->bottomLeft}};
            } else if (std::holds_alternative<bool>(value)) {
                return Refuse(plan, kForms);
            }
            for (size_t i = 0; i < radii.size(); ++i) {
                plan.leaves.push_back({MemberPath(plan.path, kCornerMembers[i]), std::move(radii[i])});
            }
            return {};
        }

        std::expected<void, PropertyError> PlanTurn(SceneSetPlan& plan, const PropertyValue& value) {
            const Optional<Quat> turn = std::visit(
                [](const auto& given) -> Optional<Quat> {
                    using T = std::remove_cvref_t<decltype(given)>;
                    if constexpr (std::is_same_v<T, String>) {
                        return ParseTurnText(StringView(given));
                    } else if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) {
                        return QuatFromFiniteZDegrees(static_cast<double>(given));
                    } else {
                        return std::nullopt;
                    }
                },
                value);
            if (!turn) {
                return Refuse(plan, kDegreeTurnForms);
            }
            const Array<float, SceneSetPlan::kMaxLeaves> members = {turn->x, turn->y, turn->z, turn->w};
            for (size_t i = 0; i < members.size(); ++i) {
                plan.leaves.push_back({MemberPath(plan.path, kQuatMembers[i]), PropertyValue(std::in_place_type<double>, members[i])});
            }
            return {};
        }

        template <typename T>
        std::expected<void, PropertyError> PlanVector(SceneSetPlan& plan, const PropertyValue& value) {
            const String* const text = std::get_if<String>(&value);
            Array<T, 3> parsed{};
            if (text == nullptr || !StrictText::ParseTriple(StringView(*text), parsed[0], parsed[1], parsed[2])) {
                return Refuse(plan, Format("a vector takes a text \"x,y,z\"; a member, such as {}.x, takes a number", plan.path));
            }
            const Span<const StringView> names = MathMemberNames(MathType::Vec3);
            for (size_t i = 0; i < parsed.size(); ++i) {
                plan.leaves.push_back({MemberPath(plan.path, names[i]), PropertyValue(std::in_place_type<double>, parsed[i])});
            }
            return {};
        }

        /// The members a whole value is read and written by, in the order of the leaves of its plan; none for a leaf
        [[nodiscard]] Span<const StringView> ShapeMembers(SceneSetShape shape) {
            switch (shape) {
                case SceneSetShape::Leaf:
                case SceneSetShape::Reference:
                    break;
                case SceneSetShape::Length:
                    return {kLengthMembers.data(), kLengthMembers.size()};
                case SceneSetShape::Color:
                    return MathMemberNames(MathType::Color);
                case SceneSetShape::Corners:
                    return {kCornerMembers.data(), kCornerMembers.size()};
                case SceneSetShape::Turn:
                    return {kQuatMembers.data(), kQuatMembers.size()};
                case SceneSetShape::Vector3:
                case SceneSetShape::Vector3d:
                    return MathMemberNames(MathType::Vec3);
            }
            return {};
        }

        /// The angles of @p turn as the text a write takes, x in -90..90 and the others in -180..180
        [[nodiscard]] String FormatTurn(const Quat& turn) {
            const Vec3 degrees = turn.Normalized().ToEuler() * kDegreesPerRadian;
            // The sum turns a -0 into 0
            const auto rounded = [](float angle) { return std::round(angle * kAngleStepsPerDegree) / kAngleStepsPerDegree + 0.0f; };
            return Format("{},{},{}", rounded(degrees.x), rounded(degrees.y), rounded(degrees.z));
        }

        /// How a whole value of @p type is written
        [[nodiscard]] StringView WrittenForm(MathType type) {
            switch (type) {
                case MathType::Vec2:
                case MathType::Vec2d:
                    return Ser::kWrittenForm<Vec2>;
                case MathType::IVec2:
                    return Ser::kWrittenForm<IVec2>;
                case MathType::Vec3:
                case MathType::Vec3d:
                    return Ser::kWrittenForm<Vec3>;
                case MathType::Vec4:
                case MathType::Vec4d:
                    return Ser::kWrittenForm<Vec4>;
                case MathType::Quat:
                case MathType::Quatd:
                    return Ser::kWrittenForm<Quat>;
                case MathType::Rect:
                    return Ser::kWrittenForm<Rect>;
                case MathType::Color:
                    break;
            }
            return Ser::kWrittenForm<Color>;
        }

        /// The math type of what @p path ends at: a field held by value, or an element of a list or a map of math values
        [[nodiscard]] Optional<MathType> MathTypeAt(IComponent& component, StringView path) {
            const auto compiled = CompilePath(*TypedRef::Of(component).type, path);
            if (!compiled) {
                return std::nullopt;
            }
            // The segments past the field the fixed part ended at: each names an element of what is before it, else the type is not told here
            const TypeDesc* type = compiled->type;
            for (size_t i = 1; type != nullptr && i < compiled->tail.segments.size(); ++i) {
                type = compiled->tail.segments[i].kind != PathSegmentKind::Field ? type->element : nullptr;
            }
            return type != nullptr ? MathTypeOf(*type) : std::nullopt;
        }

        /// The shape of a whole three-component vector at @p path, Leaf for anything else
        [[nodiscard]] SceneSetShape ProbeVector(IComponent& component, const String& path) {
            const Optional<MathType> math = MathTypeAt(component, path);
            if (math == MathType::Vec3d) {
                return SceneSetShape::Vector3d;
            }
            // A value made by a visit (a script's vector field) has no type on the way: only the visit tells it
            if (math == MathType::Vec3 || AccessValue(TypedRef::Of(component), path, FieldTypeId::Of<Vec3>(), false, [](void*) {})) {
                return SceneSetShape::Vector3;
            }
            return SceneSetShape::Leaf;
        }

    }  // namespace

    std::expected<SceneReadValue, PropertyError> ReadSceneValue(IComponent& component, StringView path) {
        SceneReadValue answer;
        auto read = GetProperty(TypedRef::Of(component), path);
        if (read) {
            answer.value = std::move(*read);
            return answer;
        }
        if (read.error().code != PropertyErrorCode::not_a_value) {
            return std::unexpected(std::move(read.error()));
        }

        SceneSetPlan whole;
        whole.path = String(path);
        whole.shape = ProbeShape(component, whole.path);
        // A turn is written in degrees but read as the members of its quaternion
        if (whole.shape != SceneSetShape::Leaf && whole.shape != SceneSetShape::Turn) {
            for (const StringView member : ShapeMembers(whole.shape)) {
                whole.leaves.push_back({MemberPath(whole.path, member), {}});
            }
            auto text = ReadSceneSet(component, whole);
            if (!text) {
                return std::unexpected(std::move(text.error()));
            }
            answer.value = std::move(*text);
            return answer;
        }

        const Optional<MathType> math = MathTypeAt(component, path);
        if (!math) {
            return std::unexpected(std::move(read.error()));
        }
        for (const StringView name : MathMemberNames(*math)) {
            auto member = GetProperty(TypedRef::Of(component), MemberPath(whole.path, name));
            if (!member) {
                return std::unexpected(std::move(member.error()));
            }
            answer.members.push_back({name, std::move(*member)});
        }
        return answer;
    }

    std::expected<SceneSetPlan, PropertyError> PlanSceneSet(IComponent& component, StringView path, const PropertyValue& value) {
        SceneSetPlan plan;
        plan.path = String(path);
        auto read = GetProperty(TypedRef::Of(component), path);
        if (!read && read.error().code == PropertyErrorCode::not_found && component.Cast<UICanvasComponent>() != nullptr) {
            if (Optional<String> resolved = ResolveElementMember(component, path)) {
                plan.path = std::move(*resolved);
                read = GetProperty(TypedRef::Of(component), StringView(plan.path));
            }
        }
        if (!read && read.error().code == PropertyErrorCode::not_a_value) {
            plan.shape = ProbeShape(component, plan.path);
            // Not in ProbeShape: `scene_get` answers a vector by its members, not as a text
            if (plan.shape == SceneSetShape::Leaf) {
                plan.shape = ProbeVector(component, plan.path);
            }
            // A whole math value that no text writes takes its members only
            if (const Optional<MathType> math = MathTypeAt(component, plan.path); math && plan.shape == SceneSetShape::Leaf) {
                return Refuse(plan, Format("wants {}; got {}: set a member, such as {}.{}, or give scene_put the object", WrittenForm(*math), PropertyValueKindName(value), plan.path,
                                           MathMemberNames(*math).front()));
            }
        }
        // A reference reads as the text it holds
        if (read && std::holds_alternative<String>(*read)) {
            auto reference = FindWritableReference(TypedRef::Of(component), StringView(plan.path));
            if (!reference) {
                return std::unexpected(std::move(reference.error()));
            }
            if (*reference) {
                plan.shape = SceneSetShape::Reference;
                plan.reference = **reference;
            }
        }

        std::expected<void, PropertyError> planned;
        switch (plan.shape) {
            case SceneSetShape::Leaf:
            case SceneSetShape::Reference:
                plan.leaves.push_back({plan.path, value});
                break;
            case SceneSetShape::Length:
                planned = PlanLength(plan, value);
                break;
            case SceneSetShape::Color:
                planned = PlanColor(plan, value);
                break;
            case SceneSetShape::Corners:
                planned = PlanCorners(plan, value);
                break;
            case SceneSetShape::Turn:
                planned = PlanTurn(plan, value);
                break;
            case SceneSetShape::Vector3:
                planned = PlanVector<float>(plan, value);
                break;
            case SceneSetShape::Vector3d:
                planned = PlanVector<double>(plan, value);
                break;
        }
        if (!planned) {
            return std::unexpected(std::move(planned.error()));
        }
        return plan;
    }

    std::expected<PropertyValue, PropertyError> ReadSceneSet(IComponent& component, const SceneSetPlan& plan) {
        if (plan.shape == SceneSetShape::Leaf || plan.shape == SceneSetShape::Reference) {
            return GetProperty(TypedRef::Of(component), StringView(plan.path));
        }
        Array<PropertyValue, SceneSetPlan::kMaxLeaves> held;
        for (size_t i = 0; i < plan.leaves.size(); ++i) {
            auto read = GetProperty(TypedRef::Of(component), StringView(plan.leaves[i].path));
            if (!read) {
                return read;
            }
            held[i] = std::move(*read);
        }
        // The kind of each member is what ProbeShape (ProbeVector for a vector) told the shape by
        const auto number = [&held](size_t i) { return static_cast<float>(std::get<double>(held[i])); };
        const auto channel = [&held](size_t i) { return static_cast<unsigned char>(std::get<uint64_t>(held[i])); };
        String text;
        switch (plan.shape) {
            case SceneSetShape::Leaf:
            case SceneSetShape::Reference:
                break;
            case SceneSetShape::Length:
                text = UIText::FormatLength({number(0), EnumUtils<UIUnit>::FromString(StringView(std::get<String>(held[1])))});
                break;
            case SceneSetShape::Color:
                text = UIText::FormatColor({channel(0), channel(1), channel(2), channel(3)});
                break;
            case SceneSetShape::Corners:
                text = UIText::FormatCorners({number(0), number(1), number(2), number(3)});
                break;
            case SceneSetShape::Turn:
                text = FormatTurn({number(0), number(1), number(2), number(3)});
                break;
            case SceneSetShape::Vector3:
                text = Format("{},{},{}", number(0), number(1), number(2));
                break;
            case SceneSetShape::Vector3d:
                text = Format("{},{},{}", std::get<double>(held[0]), std::get<double>(held[1]), std::get<double>(held[2]));
                break;
        }
        return PropertyValue(std::in_place_type<String>, std::move(text));
    }

}  // namespace BECore
