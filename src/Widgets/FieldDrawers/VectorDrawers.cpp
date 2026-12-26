#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <EASTL/algorithm.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <Widgets/SceneEditor/FieldPresentation.h>
#include <Widgets/SceneEditor/NumberField.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr size_t kIdSize = 32;

        /// The ImGui data type of the scalar of a vector, so a caller cannot pair a `double` with the float one
        template <typename TScalar>
        constexpr ImGuiDataType kDataTypeOf = ImGuiDataType_Float;
        template <>
        constexpr ImGuiDataType kDataTypeOf<double> = ImGuiDataType_Double;

        /// One number of a vector
        template <typename TScalar>
        struct VectorPart {
            const char* name;
            TScalar* value;
        };

        /// The parts on one row as wide as another field, then the name of the vector, unless it stands on the left
        template <typename TScalar>
        bool EditParts(const FieldDrawerContext& context, Span<const VectorPart<TScalar>> parts) {
            FieldPresentation::Presentation presentation = FieldPresentation::Describe(context.attributes, FieldPresentation::NumberKind::Float);
            presentation.tooltip = {};  // the inspector shows it over the whole row
            const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
            // Between a number and its name, and between two parts
            float taken = spacing * static_cast<float>(2 * parts.size() - 1);
            for (const VectorPart<TScalar>& part : parts) {
                taken += ImGui::CalcTextSize(part.name).x;
            }
            const float width = eastl::max((ImGui::CalcItemWidth() - taken) / static_cast<float>(parts.size()), ImGui::GetFrameHeight());

            bool changed = false;
            for (size_t i = 0; i < parts.size(); ++i) {
                if (i > 0) {
                    ImGui::SameLine(0.0f, spacing);
                }
                char id[kIdSize];
                snprintf(id, sizeof(id), "%d_%s", context.id, parts[i].name);
                ImGui::SetNextItemWidth(width);
                changed |= DrawNumber(parts[i].name, id, presentation, *parts[i].value, kDataTypeOf<TScalar>, {.part = true});
            }
            if (!AreNamesOnLeft()) {
                ImGui::SameLine(0.0f, spacing);
                ImGui::TextUnformatted(context.name.data(), context.name.data() + context.name.size());
            }
            return changed;
        }

        bool EditVec2(const FieldDrawerContext& context, Vec2& value) {
            const VectorPart<float> parts[] = {{"x", &value.x}, {"y", &value.y}};
            return EditParts<float>(context, parts);
        }

        bool EditVec3(const FieldDrawerContext& context, Vec3& value) {
            const VectorPart<float> parts[] = {{"x", &value.x}, {"y", &value.y}, {"z", &value.z}};
            return EditParts<float>(context, parts);
        }

        bool EditVec2d(const FieldDrawerContext& context, Vec2d& value) {
            const VectorPart<double> parts[] = {{"x", &value.x}, {"y", &value.y}};
            return EditParts<double>(context, parts);
        }

        bool EditVec3d(const FieldDrawerContext& context, Vec3d& value) {
            const VectorPart<double> parts[] = {{"x", &value.x}, {"y", &value.y}, {"z", &value.z}};
            return EditParts<double>(context, parts);
        }

        bool EditRect(const FieldDrawerContext& context, Rect& value) {
            const VectorPart<float> parts[] = {{"x", &value.x}, {"y", &value.y}, {"w", &value.w}, {"h", &value.h}};
            return EditParts<float>(context, parts);
        }

    }  // namespace

    void AddVectorFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForType<Vec2>(EditVec2);
        drawers.SetForType<Vec3>(EditVec3);
        drawers.SetForType<Vec2d>(EditVec2d);
        drawers.SetForType<Vec3d>(EditVec3d);
        drawers.SetForType<Rect>(EditRect);
    }

}  // namespace BECore
