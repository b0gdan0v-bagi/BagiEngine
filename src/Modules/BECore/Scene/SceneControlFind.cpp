#include "SceneControlFind.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlProperty.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneControlAnswers.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneTreeListing.h>

namespace BECore {

    namespace {

        constexpr StringView kNameKey = "name";
        constexpr StringView kComponentKey = "component";
        constexpr StringView kFieldKey = "field";
        constexpr StringView kValueKey = "value";
        constexpr StringView kLimitKey = "limit";

        /// What the handler of one registration shares
        struct FindSource : RefCounted {
            explicit FindSource(SceneProvider provider) : find(std::move(provider)) {}

            SceneProvider find;
        };

        /// What a request asks for; a node has to meet every part that is set
        struct FindCriteria {
            Optional<String> name;
            Optional<String> component;
            /// The path of the field, read once; with `value`
            Optional<PropertyPath> field;
            Optional<PropertyValue> value;
        };

        /// Whether @p value is in the range of `float`, so that it may be narrowed to one
        [[nodiscard]] bool FitsFloat(double value) {
            return std::abs(value) <= std::numeric_limits<float>::max();
        }

        /// A `float` field is read as the `double` of its value, which a decimal such as 0.1 does not equal: a held value that a `float` gives back
        /// is compared with the wanted number narrowed as well
        [[nodiscard]] bool RealsEqual(double held, double wanted) {
            if (held == wanted) {
                return true;
            }
            return FitsFloat(held) && FitsFloat(wanted) && static_cast<float>(held) == held && static_cast<float>(held) == static_cast<float>(wanted);
        }

        /// Whole numbers compare exactly (a `uint64_t` above the `int64_t` range is never an `int64_t`), anything else through `double`; no coercion between a
        /// number, a text and a bool
        [[nodiscard]] bool ValuesEqual(const PropertyValue& held, const PropertyValue& wanted) {
            return std::visit(
                [](const auto& left, const auto& right) {
                    using Left = std::decay_t<decltype(left)>;
                    using Right = std::decay_t<decltype(right)>;
                    constexpr bool leftIsNumber = std::is_arithmetic_v<Left> && !std::is_same_v<Left, bool>;
                    constexpr bool rightIsNumber = std::is_arithmetic_v<Right> && !std::is_same_v<Right, bool>;
                    if constexpr (std::is_same_v<Left, double> && std::is_same_v<Right, double>) {
                        return RealsEqual(left, right);
                    } else if constexpr (std::is_same_v<Left, Right>) {
                        return left == right;
                    } else if constexpr (!leftIsNumber || !rightIsNumber) {
                        return false;
                    } else if constexpr (std::is_floating_point_v<Left> || std::is_floating_point_v<Right>) {
                        return static_cast<double>(left) == static_cast<double>(right);
                    } else if constexpr (std::is_signed_v<Left> != std::is_signed_v<Right>) {
                        if constexpr (std::is_signed_v<Left>) {
                            return left >= 0 && static_cast<uint64_t>(left) == right;
                        } else {
                            return right >= 0 && left == static_cast<uint64_t>(right);
                        }
                    } else {
                        return left == right;
                    }
                },
                held, wanted);
        }

        [[nodiscard]] bool Matches(const SceneNode& node, const FindCriteria& criteria) {
            if (criteria.name && node.GetName().ToStringView().find(StringView(*criteria.name)) == StringView::npos) {
                return false;
            }
            if (!criteria.component) {
                return true;
            }
            for (const auto& component : node.GetComponents()) {
                if (component->GetTypeMeta().typeName != StringView(*criteria.component)) {
                    continue;
                }
                if (!criteria.field) {
                    return true;
                }
                const std::expected<PropertyValue, PropertyError> held = GetProperty(TypedRef::Of(*component), *criteria.field);
                if (held && ValuesEqual(*held, *criteria.value)) {
                    return true;
                }
            }
            return false;
        }

        /// The criteria of @p params, or the `invalid_params` of none, of a `field` without its `value` or `component`, or of a member the method does not know
        [[nodiscard]] std::expected<FindCriteria, ControlError> ReadCriteria(JsonView params) {
            String key;
            for (const JsonMember member : params.Members()) {
                member.key.ReadText(key);
                if (key != kNameKey && key != kComponentKey && key != kFieldKey && key != kValueKey && key != kLimitKey) {
                    return RefuseInvalidParams(Format("'{}' is not a parameter of scene_find: it takes name, component, field, value and limit", ShownClientText(key)));
                }
            }
            FindCriteria criteria;
            const auto readText = [&params](StringView text, Optional<String>& target) -> Optional<ControlError> {
                if (!FindGivenParam(params, text)) {
                    return std::nullopt;
                }
                auto read = RequireParamString(params, text);
                if (!read) {
                    return std::move(read.error());
                }
                target = std::move(*read);
                return std::nullopt;
            };
            if (const Optional<ControlError> refused = readText(kNameKey, criteria.name)) {
                return std::unexpected(*refused);
            }
            if (const Optional<ControlError> refused = readText(kComponentKey, criteria.component)) {
                return std::unexpected(*refused);
            }
            const bool hasField = FindGivenParam(params, kFieldKey).has_value();
            // A `null` is a value to compare with once there is a field, and left out without one
            const bool hasValue = hasField ? FindParam(params, kValueKey).has_value() : FindGivenParam(params, kValueKey).has_value();
            if (hasField != hasValue) {
                return RefuseInvalidParams("'field' and 'value' go together: the node's component holds that value in that field");
            }
            if (hasField) {
                if (!criteria.component) {
                    return RefuseInvalidParams("'field' needs 'component': the type of the component whose field is compared");
                }
                const auto text = RequireParamString(params, kFieldKey);
                if (!text) {
                    return std::unexpected(text.error());
                }
                auto path = ParsePropertyPath(*text);
                if (!path) {
                    return std::unexpected(MakeControlError(EnumUtils<PropertyErrorCode>::ToString(path.error().code), path.error().message));
                }
                criteria.field = std::move(*path);
                auto value = ReadPropertyValue(params);
                if (!value) {
                    return std::unexpected(std::move(value.error()));
                }
                criteria.value = std::move(*value);
            }
            if (!criteria.name && !criteria.component) {
                return RefuseInvalidParams("give at least one of name and component; scene_tree lists every node");
            }
            return criteria;
        }

        void HandleSceneFind(ControlCall& call, SceneProvider& activeScene) {
            const auto criteria = ReadCriteria(call.Params());
            if (!criteria) {
                call.Fail(criteria.error());
                return;
            }
            const auto limit = ReadParamCount(call.Params(), kLimitKey, SceneControlLimits::kDefaultTreeNodes, 1, SceneControlLimits::kMaxTreeNodes);
            if (!limit) {
                call.Fail(limit.error());
                return;
            }
            const auto scene = RequireActiveScene(activeScene);
            if (!scene) {
                call.Fail(scene.error());
                return;
            }
            SceneTreeAnswer answer;
            answer.scene = TextView((*scene)->GetName().ToStringView());
            if (const Vec3d& origin = (*scene)->GetOrigin(); origin != Vec3d{}) {
                answer.origin = origin;
            }
            const auto matches = [&criteria](const SceneNode& node) { return Matches(node, *criteria); };
            SceneTreeListing listing(answer, *limit, matches);
            listing.AddChildren((*scene)->GetRootNode(), 0, false);
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterSceneFindControl(ControlService& service, SceneProvider activeScene) {
        const IntrusivePtr<FindSource> source = New<FindSource>(std::move(activeScene));
        service.RegisterHandler("scene_find", [source](ControlCall& call) { HandleSceneFind(call, source->find); });
        service.DescribeMethod("scene_find",
                               {"The nodes of the active scene that meet every criterion given, listed as scene_tree lists them",
                                {{String(kNameKey), "string", false, "A text the node's name contains (case-sensitive)"},
                                 {String(kComponentKey), "string", false, "The type name of a component the node holds"},
                                 {String(kFieldKey), "string", false, "With value: a property path (as in scene_get) of that component; needs component"},
                                 {String(kValueKey), "any", false, "With field: the boolean, number or string the field holds; a number equals a number of any width, no other kind converts"},
                                 {String(kLimitKey), "integer", false, Format("The most nodes to list, {} by default", SceneControlLimits::kDefaultTreeNodes)}},
                                /*quiet=*/true});
    }

}  // namespace BECore
