#pragma once

#include <BECore/Types/Types.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/SceneEditor/FieldPresentation.h>
#include <Widgets/SceneEditor/FieldTooltips.h>
#include <bit>
#include <cfloat>
#include <imgui.h>

namespace BECore {

    /// While it lives, the frames of the fields have the colour of the axis @p name names (`FieldPresentation::AxisOf`); another name changes nothing
    class ScopedAxisTint {
    public:
        explicit ScopedAxisTint(StringView name);
        ~ScopedAxisTint();
        ScopedAxisTint(const ScopedAxisTint&) = delete;
        ScopedAxisTint& operator=(const ScopedAxisTint&) = delete;

    private:
        bool _pushed = false;
    };

    /// The cell of a number's name on the screen
    struct NumberNameRect {
        ImVec2 min;
        ImVec2 max;
    };

    /// Where DrawNumber puts the name with names on the left (AreNamesOnLeft); elsewhere the name follows its number
    struct NumberNamePlace {
        bool part = false;               ///< one number of several on a row: its letter stands before its own field, in the width set for that
        Optional<NumberNameRect> drawn;  ///< the name stands in its column already (a field with a presence check box)
        float trailing = 0.0f;           ///< what the column layout leaves free right of the field
    };

    namespace Detail {

        /// A drag of a number's name: the bits the caller gave at the press and how far the pointer went since
        struct NumberNameDrag {
            uint64_t atPress = 0;
            float pixels = 0.0f;
        };

        /// The item of `DrawNumberName`; @p value is what a press in this frame keeps. Empty while the pointer drags nothing
        Optional<NumberNameDrag> DrawNumberNameItem(StringView name, const char* id, uint64_t value, const Optional<NumberNameRect>& drawn);

        /// With names on the left, draws the name ahead of the number's field as @p place says and answers its cell
        NumberNameRect DrawNameAhead(StringView name, const NumberNamePlace& place);

    }  // namespace Detail

    /**
     * @brief The name of a number; a press on it and a horizontal drag change the number
     *
     * The name is an item of its own, `<name>##label_<id>`, over the text, and takes no room beyond it. In a disabled scope it does not drag.
     *
     * @param value The number as it is now: what a drag that starts in this frame counts from
     * @param drawn The cell of a name that is drawn already; empty draws the name on the line of the field drawn last
     * @return The value the drag asks for (`FieldPresentation::DraggedValue`); empty while the pointer drags nothing
     */
    template <typename T>
    Optional<T> DrawNumberName(StringView name, const char* id, const FieldPresentation::Presentation& presentation, T value, const Optional<NumberNameRect>& drawn = {}) {
        // The press keeps the number exactly: in a double, or as it is when a double cannot hold it
        using THeld = std::conditional_t<FieldPresentation::WideInteger<T>, T, double>;
        const Optional<Detail::NumberNameDrag> drag = Detail::DrawNumberNameItem(name, id, std::bit_cast<uint64_t>(static_cast<THeld>(value)), drawn);
        if (!drag) {
            return {};
        }
        return FieldPresentation::DraggedValue(presentation, static_cast<T>(std::bit_cast<THeld>(drag->atPress)), drag->pixels);
    }

    /**
     * @brief One number of the inspector: the field in the mono font under the hidden label `##<id>`, and its name (DrawNumberName)
     *
     * ImGui draws the label of a drag field with the font of the field, so the name is drawn apart and stays in the UI font. The name follows the field;
     * with names on the left it comes first, as @p place says. The field is a slider or a drag as @p presentation says, an edit of either goes through
     * `FieldPresentation::ConstrainValue`, and the tooltip shows over both.
     *
     * @return True when the user changed @p value
     */
    template <typename T>
    bool DrawNumber(StringView name, const char* id, const FieldPresentation::Presentation& presentation, T& value, ImGuiDataType dataType, const NumberNamePlace& place = {}) {
        constexpr size_t kLabelSize = 32;
        // A tooltip is a string literal of the reflection or a text of FieldTooltips, so its view ends with a null
        const char* const tooltip = presentation.tooltip.empty() ? nullptr : presentation.tooltip.data();
        ImGui::BeginDisabled(presentation.disabled);
        char label[kLabelSize];
        snprintf(label, sizeof(label), "##%s", id);
        bool changed = false;
        const auto dragByName = [&](const Optional<NumberNameRect>& drawn) {
            if (const Optional<T> dragged = DrawNumberName(name, id, presentation, value, drawn)) {
                changed |= *dragged != value;
                value = *dragged;
            }
            if (drawn) {
                ShowNameTooltip(name, drawn->max.x - drawn->min.x, tooltip);
            } else {
                WrappedItemTooltip(tooltip);
            }
        };
        const bool nameAhead = AreNamesOnLeft();
        if (nameAhead) {
            const float partWidth = ImGui::CalcItemWidth();
            dragByName(Detail::DrawNameAhead(name, place));
            // The items of the name took the width set for the field
            ImGui::SetNextItemWidth(place.part ? partWidth : -(place.trailing + FLT_MIN));
        }
        bool edited = false;
        {
            const ScopedAxisTint tint(name);
            const ScopedMonoFont mono;
            if (presentation.widget == FieldPresentation::NumberWidget::Slider) {
                const T low = FieldPresentation::FromDouble<T>(presentation.rangeMin);
                const T high = FieldPresentation::FromDouble<T>(presentation.rangeMax);
                edited = ImGui::SliderScalar(label, dataType, &value, &low, &high);
            } else {
                edited = ImGui::DragScalar(label, dataType, &value, static_cast<float>(presentation.speed));
            }
        }
        WrappedItemTooltip(tooltip);
        if (edited) {
            value = FieldPresentation::ConstrainValue(presentation, value);
            changed = true;
        }
        if (!nameAhead) {
            dragByName({});
        }
        ImGui::EndDisabled();
        return changed;
    }

}  // namespace BECore
