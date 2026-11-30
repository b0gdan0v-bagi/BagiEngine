#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec3.h>
#include <EASTL/algorithm.h>
#include <Widgets/FieldDrawers/BuiltInFieldDrawers.h>
#include <Widgets/SceneEditor/FieldPresentation.h>
#include <Widgets/SceneEditor/NumberField.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr size_t kIdSize = 32;

        /// One number of a vector
        struct VectorPart {
            const char* name;
            float* value;
        };

        /// The parts on one row as wide as another field, then the name of the vector
        bool EditParts(const FieldDrawerContext& context, Span<const VectorPart> parts) {
            FieldPresentation::Presentation presentation = FieldPresentation::Describe(context.attributes, FieldPresentation::NumberKind::Float);
            presentation.tooltip = {};  // the inspector shows it over the whole row
            const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
            // Between a number and its name, and between two parts
            float taken = spacing * static_cast<float>(2 * parts.size() - 1);
            for (const VectorPart& part : parts) {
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
                changed |= DrawNumber(parts[i].name, id, presentation, *parts[i].value, ImGuiDataType_Float);
            }
            ImGui::SameLine(0.0f, spacing);
            ImGui::TextUnformatted(context.name.data(), context.name.data() + context.name.size());
            return changed;
        }

        bool EditVec2(const FieldDrawerContext& context, Vec2& value) {
            const VectorPart parts[] = {{"x", &value.x}, {"y", &value.y}};
            return EditParts(context, parts);
        }

        bool EditVec3(const FieldDrawerContext& context, Vec3& value) {
            const VectorPart parts[] = {{"x", &value.x}, {"y", &value.y}, {"z", &value.z}};
            return EditParts(context, parts);
        }

        bool EditRect(const FieldDrawerContext& context, Rect& value) {
            const VectorPart parts[] = {{"x", &value.x}, {"y", &value.y}, {"w", &value.w}, {"h", &value.h}};
            return EditParts(context, parts);
        }

    }  // namespace

    void AddVectorFieldDrawers(FieldDrawerList& drawers) {
        drawers.SetForType<Vec2>(EditVec2);
        drawers.SetForType<Vec3>(EditVec3);
        drawers.SetForType<Rect>(EditRect);
    }

}  // namespace BECore
