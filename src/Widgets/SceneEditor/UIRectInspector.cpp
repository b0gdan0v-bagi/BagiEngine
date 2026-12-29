#include "UIRectInspector.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/UI/UIAnchorPresets.h>
#include <BECore/UI/UIElementDrag.h>
#include <BECore/UI/UILayout.h>
#include <BECore/UI/UIRectEdit.h>
#include <Widgets/FieldDrawers/AnchorGrid.h>
#include <Widgets/FieldDrawers/FieldDrawers.h>
#include <Widgets/ImGuiFonts.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kFieldWidth = 72.0f;
        constexpr float kPairWidth = 150.0f;
        constexpr float kAnchorDragSpeed = 0.005f;
        constexpr float kPercentDragSpeed = 0.1f;
        constexpr float kUnitDragSpeed = 1.0f;
        constexpr float kFlexDragSpeed = 0.05f;
        constexpr float kUnitSwitchSpacing = 2.0f;  // between a number and its px / % button
        constexpr size_t kRegionBufferSize = 128;
        constexpr char kNotPublished[] = " (not published)";
        constexpr size_t kButtonLabelSize = 64;  // "Anchor: " with the longest preset name and the button's id

        /// Drag fields in the mono font with their name in the UI font after them, or in its column with names on the left (ImGui draws
        /// the label of a drag field with the font of the field, so @p id is hidden: it starts with `##`). One to four floats; the width
        /// is the next item width, or all that the column leaves.
        bool DragFloatsNamed(const char* name, const char* id, float* values, int count, float speed, const char* format) {
            const bool namesOnLeft = AreNamesOnLeft();
            if (namesOnLeft) {
                BeginNamedValue(name);
            }
            bool changed = false;
            {
                const ScopedMonoFont mono;
                changed = ImGui::DragScalarN(id, ImGuiDataType_Float, values, count, speed, nullptr, nullptr, format);
            }
            if (!namesOnLeft) {
                ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
                ImGui::TextUnformatted(name);
            }
            return changed;
        }

        bool Contains(const UIElement& root, const UIElement* target) {
            for (const auto& child : root.children) {
                if (child.Get() == target || Contains(*child.Get(), target)) {
                    return true;
                }
            }
            return false;
        }

        /// A number with its unit switch: px and % of the parent's extent on this axis. The switch converts the number so that the layout stays.
        bool InspectLength(const char* label, UILength& length, float parentExtent) {
            bool changed = false;
            ImGui::PushID(label);
            const bool namesOnLeft = AreNamesOnLeft();
            float width = kFieldWidth;
            if (namesOnLeft) {
                BeginNamedValue(label);
                const float unitSwitch = ImGui::CalcTextSize("px").x + 2.0f * ImGui::GetStyle().FramePadding.x + kUnitSwitchSpacing;
                width = ImGui::CalcItemWidth() - unitSwitch;
            }
            ImGui::SetNextItemWidth(width);
            const float speed = length.unit == UIUnit::Percent ? kPercentDragSpeed : kUnitDragSpeed;
            {
                const ScopedMonoFont mono;
                changed |= ImGui::DragFloat("##value", &length.value, speed, 0.0f, 0.0f, "%.2f");
            }
            ImGui::SameLine(0.0f, kUnitSwitchSpacing);
            const bool percent = length.unit == UIUnit::Percent;
            if (ImGui::SmallButton(percent ? "%" : "px")) {
                if (const auto converted = UIRectEdit::ConvertUnit(length, percent ? UIUnit::Pixels : UIUnit::Percent, parentExtent)) {
                    length = *converted;
                    changed = true;
                }
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                ImGui::SetTooltip("Switch px / %% (the layout stays); needs a parent with a size");
            }
            if (!namesOnLeft) {
                ImGui::SameLine();
                ImGui::TextUnformatted(label);
            }
            ImGui::PopID();
            return changed;
        }

        bool InspectVec2(const char* name, const char* id, Vec2& value) {
            float values[2] = {value.x, value.y};
            ImGui::SetNextItemWidth(kPairWidth);
            if (DragFloatsNamed(name, id, values, 2, kAnchorDragSpeed, "%.3f")) {
                value = Vec2(values[0], values[1]);
                return true;
            }
            return false;
        }

        /// @p spec with these anchors, kept where it is laid out now (UIRectEdit), written as the shorthand when they are one of the ten
        UIRectEditResult WithAnchors(const Rect& box, const UIRectSpec& spec, const Vec2& min, const Vec2& max, const Vec2& pivot) {
            const Rect wanted = UILayout::ResolveRect(box, spec);
            UIRectSpec candidate = spec;
            candidate.anchorMin = min;
            candidate.anchorMax = max;
            candidate.pivot = pivot;
            UIRectEditResult result = UIRectEdit::SpecForRect(box, candidate, wanted);
            UIAnchorPresets::Simplify(result.spec);
            return result;
        }

        bool InspectRegion(const UICanvasComponent& canvas, const UIElement& element, UIRectSpec& spec) {
            bool changed = false;
            ImGui::SetNextItemWidth(kPairWidth);
            if (ImGui::BeginCombo(BeginNamedLabel("##Region##region"), spec.region.Empty() ? "(none)" : spec.region.CStr())) {
                if (ImGui::Selectable("(none)", spec.region.Empty())) {
                    spec.region = PoolString{};
                    changed = true;
                }
                const ScratchScope scratch;
                ArenaVector<PoolString> choices{ArenaAllocator(scratch.GetArena())};
                UIRectEdit::RegionChoices(canvas.GetRegions(), spec.region, choices);
                for (const PoolString& name : choices) {
                    const char* label = name.CStr();
                    char unpublished[kRegionBufferSize + sizeof(kNotPublished)];
                    if (canvas.GetRegions().Find(name) == nullptr) {
                        snprintf(unpublished, sizeof(unpublished), "%s%s", label, kNotPublished);
                        label = unpublished;
                    }
                    if (ImGui::Selectable(label, name == spec.region)) {
                        spec.region = name;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }

            // A name typed by hand: applied on Enter or when the field loses focus, so the string pool does not fill with half-typed names.
            // The buffer and the ImGui id belong to one element: a name typed for A is neither written into B nor shown in B's field.
            static char buffer[kRegionBufferSize] = {};
            static const UIElement* bufferOwner = nullptr;
            if (bufferOwner != &element || !ImGui::IsAnyItemActive()) {
                snprintf(buffer, sizeof(buffer), "%s", spec.region.CStr());
                bufferOwner = &element;
            }
            ImGui::PushID(&element);
            ImGui::SetNextItemWidth(kPairWidth);
            ImGui::InputText(BeginNamedLabel("##Name##region_name"), buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue);
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                const PoolString typed = PoolString::Intern(StringView(buffer));
                if (typed != spec.region) {
                    spec.region = typed;
                    changed = true;
                }
            }
            ImGui::PopID();
            return changed;
        }

        size_t CountOverridingVariants(const UICanvasComponent& canvas, const UIElement& element) {
            if (element.name.Empty()) {
                return 0;
            }
            size_t count = 0;
            for (const UIVariant& variant : canvas.GetLayout().variants) {
                for (const UIElementOverride& entry : variant.overrides) {
                    if (entry.element == element.name) {
                        ++count;
                        break;
                    }
                }
            }
            return count;
        }

        void DrawElementNode(UIElement& element, IntrusivePtr<UIElement>& selected) {
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
            if (element.children.empty()) {
                flags |= ImGuiTreeNodeFlags_Leaf;
            }
            if (selected.Get() == &element) {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            const char* label = element.name.Empty() ? "(unnamed)" : element.name.CStr();
            const bool open = ImGui::TreeNodeEx(&element, flags, "%s", label);
            if (IsTreeRowChosen()) {
                selected = IntrusivePtr<UIElement>(&element);
            }
            if (open) {
                for (const auto& child : element.children) {
                    DrawElementNode(*child.Get(), selected);
                }
                ImGui::TreePop();
            }
        }

        bool InspectStackChild(const UIElement& parent, UIRectSpec& spec) {
            bool changed = false;
            ImGui::TextDisabled("The parent is a stack: the anchors, offsets and margin are ignored");
            changed |= InspectLength("width", spec.width, parent.rect.w);
            changed |= InspectLength("height", spec.height, parent.rect.h);
            changed |= DragFloatsNamed("flex", "##flex", &spec.flex, 1, kFlexDragSpeed, "%.2f");
            return changed;
        }

        /// The anchor preset button and the anchor and pivot fields, which keep the element where it is; @p inexactElement is set to the element when the limits kept that from being exact
        bool InspectAnchors(const Rect& box, UIElement& element, IntrusivePtr<UIElement>& inexactElement) {
            UIRectSpec& spec = element.style.rect;
            bool changed = false;
            const auto apply = [&](const UIRectEditResult& result) {
                spec = result.spec;
                inexactElement = result.exact ? IntrusivePtr<UIElement>() : IntrusivePtr<UIElement>(&element);
                changed = true;
            };
            const bool hasBox = !box.IsEmpty();

            const UIAnchorPreset* current = UIAnchorPresets::Match(spec);
            ImGui::BeginDisabled(!hasBox);
            char presetLabel[kButtonLabelSize];
            snprintf(presetLabel, sizeof(presetLabel), "Anchor: %s##preset_button", current ? UIAnchorPresets::Name(*current) : "Custom");
            if (ImGui::Button(presetLabel)) {
                ImGui::OpenPopup("##anchor_presets");
            }
            if (ImGui::BeginPopup("##anchor_presets")) {
                ImGui::TextDisabled("Shift: also the pivot, Alt: also the position");
                if (const UIAnchorPreset* clicked = DrawAnchorGrid(current)) {
                    const ImGuiIO& io = ImGui::GetIO();
                    const UIAnchorApplyMode mode{.setPivot = io.KeyShift, .setPosition = io.KeyAlt};
                    apply(UIAnchorPresets::Apply(box, spec, *clicked, mode));
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::EndDisabled();

            const UIEffectiveAnchors anchors = UILayout::EffectiveAnchors(spec);
            Vec2 anchorMin = anchors.min;
            Vec2 anchorMax = anchors.max;
            Vec2 pivot = anchors.pivot;
            bool anchorsEdited = false;
            ImGui::BeginDisabled(!hasBox);
            anchorsEdited |= InspectVec2("Anchor min", "##anchor_min", anchorMin);
            anchorsEdited |= InspectVec2("Anchor max", "##anchor_max", anchorMax);
            anchorsEdited |= InspectVec2("Pivot", "##pivot", pivot);
            ImGui::EndDisabled();
            if (anchorsEdited) {
                apply(WithAnchors(box, spec, anchorMin, anchorMax, pivot));
            }
            return changed;
        }

        bool InspectOffsets(const Rect& box, UIRectSpec& spec) {
            bool changed = false;
            // Offsets, sizes, margins: an axis that stretches ignores its offset and size, a point axis ignores its margin
            const UIEffectiveAnchors now = UILayout::EffectiveAnchors(spec);
            const bool stretchX = now.min.x < now.max.x;
            const bool stretchY = now.min.y < now.max.y;

            ImGui::BeginDisabled(stretchX);
            changed |= InspectLength("x", spec.x, box.w);
            changed |= InspectLength("width", spec.width, box.w);
            ImGui::EndDisabled();
            ImGui::BeginDisabled(stretchY);
            changed |= InspectLength("y", spec.y, box.h);
            changed |= InspectLength("height", spec.height, box.h);
            ImGui::EndDisabled();

            ImGui::BeginDisabled(!stretchX);
            float horizontal[2] = {spec.margin.left, spec.margin.right};
            ImGui::SetNextItemWidth(kPairWidth);
            if (DragFloatsNamed("Margin left, right", "##margin_x", horizontal, 2, kUnitDragSpeed, "%.1f")) {
                spec.margin.left = horizontal[0];
                spec.margin.right = horizontal[1];
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::BeginDisabled(!stretchY);
            float vertical[2] = {spec.margin.top, spec.margin.bottom};
            ImGui::SetNextItemWidth(kPairWidth);
            if (DragFloatsNamed("Margin top, bottom", "##margin_y", vertical, 2, kUnitDragSpeed, "%.1f")) {
                spec.margin.top = vertical[0];
                spec.margin.bottom = vertical[1];
                changed = true;
            }
            ImGui::EndDisabled();
            return changed;
        }

    }  // namespace

    void DrawUIElementTree(UICanvasComponent& canvas, IntrusivePtr<UIElement>& selected) {
        UIElement& root = canvas.GetRoot();
        if (selected && !Contains(root, selected.Get())) {
            selected = nullptr;
        }
        if (root.children.empty()) {
            ImGui::TextDisabled("The canvas has no elements");
            return;
        }
        for (const auto& child : root.children) {
            DrawElementNode(*child.Get(), selected);
        }
    }

    bool InspectUIRect(UICanvasComponent& canvas, UIElement& element, IntrusivePtr<UIElement>& inexactElement) {
        const UIElement* parent = canvas.GetRoot().FindParentOf(element);
        if (!parent) {
            ImGui::TextDisabled("The element is not in this canvas");
            return false;
        }
        if (!canvas.GetLayout().HasLayout()) {
            ImGui::TextDisabled("The canvas has not been laid out yet");
            return false;
        }

        UIRectSpec& spec = element.style.rect;

        const size_t variantCount = CountOverridingVariants(canvas, element);
        if (variantCount > 0) {
            ImGui::TextColored(GetImGuiPalette().warning, "%zu variant(s) of this canvas override this element: the shape in effect may differ from this style", variantCount);
        }

        if (parent->layout == UILayoutKind::Stack) {
            const bool changed = InspectStackChild(*parent, spec);
            if (changed) {
                canvas.Invalidate();
            }
            return changed;
        }

        const Rect box = UIElementDrag::BoxOf(canvas.GetLayout(), *parent, element, element.style.rect.region);  // of the style the inspector edits, not of `active`
        if (box.IsEmpty()) {
            ImGui::TextColored(GetImGuiPalette().warning, "The box of the element has no size now (a hidden parent?): the anchor presets and the unit switch are off");
        }

        const bool anchorsChanged = InspectAnchors(box, element, inexactElement);
        bool placementChanged = InspectOffsets(box, spec);
        placementChanged |= InspectRegion(canvas, element, spec);
        // Any other edit of the rect leaves nothing to warn about
        if (placementChanged && !anchorsChanged) {
            inexactElement = nullptr;
        }
        const bool changed = anchorsChanged || placementChanged;

        if (inexactElement.Get() == &element) {
            ImGui::TextColored(GetImGuiPalette().warning, "The limits or the aspect ratio keep the element from staying exactly where it was");
        }
        if (changed) {
            canvas.Invalidate();
        }
        return changed;
    }

}  // namespace BECore
