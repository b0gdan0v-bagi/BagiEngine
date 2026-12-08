#include "ComponentInspectors.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/ChangeToRandomColorDebugComponent.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <EASTL/unordered_map.h>
#include <Widgets/AssetBrowser/AssetDrag.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Feedback/TouchFlashDraw.h>
#include <Widgets/Feedback/TouchHighlights.h>
#include <Widgets/FieldDrawers/AssetPicker.h>
#include <Widgets/Icons/IconsLucide.h>
#include <Widgets/SceneEditor/ComponentBaseline.h>
#include <Widgets/SceneEditor/DefaultMarkDraw.h>
#include <Widgets/SceneEditor/FieldTooltips.h>
#include <Widgets/SceneEditor/ImGuiPropertyVisitor.h>
#include <Widgets/SceneEditor/InspectorNumbers.h>
#include <Widgets/SceneEditor/NumberField.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr float kSourceRectFieldWidth = 60.0f;
        /// Pixels of the source rect per pixel of mouse travel
        constexpr double kSourceRectDragSpeed = 0.5;
        constexpr size_t kNewActionNameBytes = 128;
        /// The name typed for a new action, with its terminating zero
        using NewActionDraft = Array<char, kNewActionNameBytes>;

        HashMap<uint64_t, InspectorFunc>& GetRegistry() {
            static HashMap<uint64_t, InspectorFunc> reg;
            return reg;
        }

        /// The help of the component being inspected, for ShowFieldHelp: a custom inspector gets its component alone, so there is no argument to pass it by
        const ComponentFieldHelp* activeHelp = nullptr;

        /// While it lives, ShowFieldHelp answers with @p help; null: with nothing
        class ScopedActiveHelp {
        public:
            explicit ScopedActiveHelp(const ComponentFieldHelp* help) : _previous(activeHelp) {
                activeHelp = help;
            }
            ~ScopedActiveHelp() {
                activeHelp = _previous;
            }
            ScopedActiveHelp(const ScopedActiveHelp&) = delete;
            ScopedActiveHelp& operator=(const ScopedActiveHelp&) = delete;

        private:
            const ComponentFieldHelp* _previous;
        };

        /// The marks of the fields no control of the inspector stands for, a line each, flashing with its field; @p shown are the fields that have one
        void DrawMarkLines(const ComponentTouches& touches, Span<const InspectorNumber> shown = {}) {
            touches.highlights.ForEachMark(touches.nodeId, touches.component, [&touches, shown](StringView field, const ControlClient& client) {
                for (const InspectorNumber& number : shown) {
                    if (number.field == field) {
                        return;
                    }
                }
                DrawTouchMark(client, field, field);
                FillItemWithTouchFlash(touches.highlights.FieldAlpha(touches.nodeId, touches.component, field));
            });
        }

        /**
         * The numbers the inspector shows for @p component. A transform shown in three dimensions stays so while an item is held: a drag that takes
         * the z back to 0 would otherwise lose its field under the pointer
         */
        Span<const InspectorNumber> ChooseNumbers(const IComponent& component) {
            if (component.GetTypeMeta().typeHash != TransformComponent::GetStaticTypeMeta().typeHash) {
                return InspectorNumbersOf(component);
            }
            ImGuiStorage& storage = *ImGui::GetStateStorage();
            const ImGuiID wasSpatial = ImGui::GetID(static_cast<const void*>(&component));
            const bool spatial = (storage.GetBool(wasSpatial) && ImGui::IsAnyItemActive()) || IsSpatialTransform(static_cast<const TransformComponent&>(component));
            storage.SetBool(wasSpatial, spatial);
            return InspectorNumbersOf(component, spatial);
        }

        /// Draws @p numbers as the generic inspector draws the fields they stand for, so a mark, a default mark and the help stay with each
        bool DrawInspectorNumbers(IComponent& component, Span<const InspectorNumber> numbers, ImGuiPropertyVisitor& visitor) {
            bool changed = false;
            // Ids of each view's own: a held item of one is never taken for the number another has in its place
            ImGui::PushID(static_cast<const void*>(numbers.data()));
            for (size_t i = 0; i < numbers.size();) {
                // The numbers of one field stand in one bracket, so the field has one mark, one reset arrow and one flash
                const StringView field = numbers[i].field;
                visitor.BeginField(FieldAttributes{});
                visitor.NameField(field);
                for (; i < numbers.size() && numbers[i].field == field; ++i) {
                    float value = numbers[i].get(component);
                    if (visitor.Visit(numbers[i].Label(), value)) {
                        numbers[i].set(component, value);
                        changed = true;
                    }
                }
                visitor.EndField();
            }
            ImGui::PopID();
            return changed;
        }

        /// The differences of a component whose inspector does not draw field by field, a line each; the field whose arrow was clicked, or empty
        StringView DrawDifferenceLines(Span<const ComponentFieldDifference> differences) {
            StringView clicked;
            for (const ComponentFieldDifference& difference : differences) {
                const float left = ImGui::GetCursorScreenPos().x;
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%.*s differs from the %s", static_cast<int>(difference.field.size()), difference.field.data(),
                                    difference.baseline == ComponentBaselineKind::Prefab ? "prefab" : "default");
                ShowFieldHelp(difference.field);
                if (DrawDefaultMark(difference, left, ImGui::GetItemRectMin().y - ImGui::GetStyle().FramePadding.y, ImGui::GetItemRectMax().y)) {
                    clicked = difference.field;
                }
            }
            return clicked;
        }

        bool DrawSourceRectNumber(StringView name, const char* id, float& value) {
            FieldPresentation::Presentation presentation = FieldPresentation::Describe(FieldAttributes{}, FieldPresentation::NumberKind::Float);
            presentation.speed = kSourceRectDragSpeed;
            if (activeHelp != nullptr) {
                presentation.tooltip = activeHelp->Of("srcRect");
            }
            return DrawNumber(name, id, presentation, value, ImGuiDataType_Float);
        }

        bool InspectSpriteRenderer(SpriteRendererComponent& s) {
            bool changed = false;

            const float spriteWidth = ImGui::CalcItemWidth();
            if (const Optional<PoolString> picked = DrawSpritePicker("sprite_id_pick", s._spriteId.ToStringView())) {
                s._spriteId = *picked;
                s.ReloadTexture();
                changed = true;
            }
            ShowFieldHelp("spriteId");
            ContinueFieldAfterPicker(spriteWidth);
            DrawPickedValue("Sprite##sprite_id", s._spriteId.ToStringView());
            ShowFieldHelp("spriteId");

            ImGui::Separator();

            // Texture path and srcRect are read-only while a sprite ID is set
            const bool lockedBySprite = !s._spriteId.Empty();
            if (lockedBySprite) {
                ImGui::BeginDisabled();
            }

            const float textureWidth = ImGui::CalcItemWidth();
            if (const Optional<PoolString> picked = DrawAssetPicker("sprite_texture_pick", AssetKind::Texture, s._texturePath.ToStringView())) {
                s._texturePath = *picked;
                s.ReloadTexture();
                changed = true;
            }
            ShowFieldHelp("texturePath");
            ContinueFieldAfterPicker(textureWidth);
            DrawPickedValue("Texture##sprite_texture", s._texturePath.ToStringView());
            if (const Optional<AssetDragPayload> dropped = AcceptAssetDrop(AssetKind::Texture)) {
                s._texturePath = PoolString::Intern(StringView(dropped->path));
                s.ReloadTexture();
                changed = true;
            }
            ShowFieldHelp("texturePath");

            ImGui::TextUnformatted("Source Rect:");
            ShowFieldHelp("srcRect");

            ImGui::PushItemWidth(kSourceRectFieldWidth);
            changed |= DrawSourceRectNumber("x", "srcRect_x", s._srcRect.x);
            ImGui::SameLine();
            changed |= DrawSourceRectNumber("y", "srcRect_y", s._srcRect.y);
            changed |= DrawSourceRectNumber("w", "srcRect_w", s._srcRect.w);
            ImGui::SameLine();
            changed |= DrawSourceRectNumber("h", "srcRect_h", s._srcRect.h);
            ImGui::PopItemWidth();

            if (lockedBySprite) {
                ImGui::EndDisabled();
            }

            // Fit is the node's choice, not the library's, so it stays editable with a sprite ID
            const auto& fitNames = EnumUtils<SpriteFit>::Names();
            const auto& fitValues = EnumUtils<SpriteFit>::Values();
            if (ImGui::BeginCombo("Fit##sprite_fit", EnumUtils<SpriteFit>::ToString(s._fit).data())) {
                for (size_t i = 0; i < fitNames.size(); ++i) {
                    const bool isSelected = (s._fit == fitValues[i]);
                    if (ImGui::Selectable(fitNames[i].data(), isSelected)) {
                        s._fit = fitValues[i];
                        changed = true;
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ShowFieldHelp("fit");

            // Blend and flip are the node's choices too (the rotation is on the TransformComponent)
            const auto& blendNames = EnumUtils<BlendMode>::Names();
            const auto& blendValues = EnumUtils<BlendMode>::Values();
            if (ImGui::BeginCombo("Blend##sprite_blend", EnumUtils<BlendMode>::ToString(s._blend).data())) {
                for (size_t i = 0; i < blendNames.size(); ++i) {
                    const bool isSelected = (s._blend == blendValues[i]);
                    if (ImGui::Selectable(blendNames[i].data(), isSelected)) {
                        s._blend = blendValues[i];
                        changed = true;
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ShowFieldHelp("blend");

            if (ImGui::Checkbox("Flip X##sprite_flip_x", &s._flipX)) {
                changed = true;
            }
            ShowFieldHelp("flipX");
            ImGui::SameLine();
            if (ImGui::Checkbox("Flip Y##sprite_flip_y", &s._flipY)) {
                changed = true;
            }
            ShowFieldHelp("flipY");

            return changed;
        }

        // Action combo; noneLabel is shown when current is empty ("(none)" / "(any)"), a draft adds a text field for it and
        // a button to register a new action
        bool ActionCombo(const char* label, StringView field, PoolString& current, const char* noneLabel, NewActionDraft* draft) {
            const auto& entries = CoreManager::GetActionsLibrary().GetAll();
            bool changed = false;

            int currentIndex = -1;
            for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
                if (entries[i] == current) {
                    currentIndex = i;
                    break;
                }
            }

            const char* preview = currentIndex >= 0 ? entries[currentIndex].CStr() : noneLabel;
            if (ImGui::BeginCombo(label, preview)) {
                if (ImGui::Selectable(noneLabel, currentIndex < 0)) {
                    current = PoolString{};
                    changed = true;
                }
                for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
                    const bool isSelected = (currentIndex == i);
                    if (ImGui::Selectable(entries[i].CStr(), isSelected)) {
                        current = entries[i];
                        changed = true;
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ShowFieldHelp(field);

            if (draft != nullptr) {
                ImGui::InputText("##new_action", draft->data(), draft->size());
                ImGui::SameLine();
                if (IconTextButton(ICON_LC_PLUS, "Add", "Add the name to the actions library")) {
                    if (draft->front() != '\0') {
                        CoreManager::GetActionsLibrary().Add(PoolString::Intern(StringView(draft->data())));
                        draft->front() = '\0';
                    }
                }
            }

            return changed;
        }

        bool InspectClickable(ClickableComponent& c, NewActionDraft& draft) {
            bool changed = ActionCombo("Action##clickable_action", "actionName", c._actionName, "(none)", &draft);

            const auto& shapeNames = EnumUtils<ClickableShape>::Names();
            const auto& shapeValues = EnumUtils<ClickableShape>::Values();
            if (ImGui::BeginCombo("Shape##clickable_shape", EnumUtils<ClickableShape>::ToString(c._shape).data())) {
                for (size_t i = 0; i < shapeNames.size(); ++i) {
                    const bool isSelected = (c._shape == shapeValues[i]);
                    if (ImGui::Selectable(shapeNames[i].data(), isSelected)) {
                        c._shape = shapeValues[i];
                        changed = true;
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ShowFieldHelp("shape");

            if (ImGui::Checkbox("Blocks input##clickable_blocks_input", &c._blocksInput)) {
                changed = true;
            }
            ShowFieldHelp("blocksInput");
            return changed;
        }

        bool InspectChangeToRandomColor(ChangeToRandomColorDebugComponent& c) {
            return ActionCombo("Filter##random_color_filter", "actionFilter", c._actionFilter, "(any)", nullptr);
        }

        const bool kInspectorsRegistered = [] {
            RegisterComponentInspector<SpriteRendererComponent>(InspectSpriteRenderer);
            RegisterComponentInspector<ClickableComponent>([draft = NewActionDraft{}](ClickableComponent& c) mutable { return InspectClickable(c, draft); });
            RegisterComponentInspector<ChangeToRandomColorDebugComponent>(InspectChangeToRandomColor);
            return true;
        }();

    }  // namespace

    void RegisterComponentInspector(uint64_t typeHash, InspectorFunc func) {
        GetRegistry()[typeHash] = eastl::move(func);
    }

    void ShowFieldHelp(StringView field) {
        if (activeHelp != nullptr) {
            WrappedItemTooltip(activeHelp->Of(field));
        }
    }

    bool RenderComponentInspector(IComponent* component, const ComponentTouches* touches, ComponentBaseline* baseline, FieldTooltips* tooltips) {
        if (!component) {
            return false;
        }

        Optional<ComponentFieldHelp> help;
        if (tooltips) {
            help.emplace(ComponentFieldHelp{*tooltips, *component});
        }
        const ComponentFieldHelp* const helpOfComponent = help ? &*help : nullptr;
        const ScopedActiveHelp activeHelp(helpOfComponent);

        const Span<const ComponentFieldDifference> differences = baseline ? baseline->Compare(*component) : Span<const ComponentFieldDifference>{};
        StringView reset;
        bool changed = false;
        const auto it = GetRegistry().find(component->GetTypeMeta().typeHash);
        if (it != GetRegistry().end()) {
            if (touches) {
                DrawMarkLines(*touches);
            }
            reset = DrawDifferenceLines(differences);
            changed = it->second(component);
            if (changed && touches) {
                touches->highlights.DismissComponent(touches->nodeId, touches->component);
            }
        } else {
            ImGuiPropertyVisitor visitor(touches, differences, helpOfComponent);
            if (const Span<const InspectorNumber> numbers = ChooseNumbers(*component); !numbers.empty()) {
                if (touches) {
                    DrawMarkLines(*touches, numbers);
                }
                changed = DrawInspectorNumbers(*component, numbers, visitor);
            } else {
                changed = component->AcceptPropertyVisitor(visitor);
                if (changed && component->WantsInspectorWrites()) {
                    component->OnPropertyWritten({});
                }
            }
            reset = visitor.ResetRequest();
        }

        // After the inspector has run, which reads the differences and may hold references into the fields
        if (!reset.empty() && baseline->Reset(*component, reset)) {
            changed = true;
            if (touches) {
                touches->highlights.Dismiss(touches->nodeId, touches->component, reset);
            }
        }
        return changed;
    }

}  // namespace BECore
