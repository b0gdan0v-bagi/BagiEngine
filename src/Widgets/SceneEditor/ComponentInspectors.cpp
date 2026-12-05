#include "ComponentInspectors.h"

#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/ChangeToRandomColorDebugComponent.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/RectComponent.h>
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

        HashMap<uint64_t, InspectorFunc>& GetRegistry() {
            static HashMap<uint64_t, InspectorFunc> reg;
            return reg;
        }

        /// The help of the component being inspected, for ShowFieldHelp: a custom inspector gets its component alone, so there is no argument to pass it by
        const ComponentFieldHelp* _activeHelp = nullptr;

        /// While it lives, ShowFieldHelp answers with @p help; null: with nothing
        class ScopedActiveHelp {
        public:
            explicit ScopedActiveHelp(const ComponentFieldHelp* help) : _previous(_activeHelp) {
                _activeHelp = help;
            }
            ~ScopedActiveHelp() {
                _activeHelp = _previous;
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
         * The numbers the inspector shows for @p component. A transform drawn field by field stays so while an item is held: a drag that takes the
         * z back to 0 would otherwise lose its field under the pointer
         */
        Span<const InspectorNumber> ChooseNumbers(const IComponent& component) {
            const Span<const InspectorNumber> numbers = InspectorNumbersOf(component);
            if (component.GetTypeMeta().typeHash != TransformComponent::GetStaticTypeMeta().typeHash) {
                return numbers;
            }
            ImGuiStorage& storage = *ImGui::GetStateStorage();
            const ImGuiID wasByField = ImGui::GetID(static_cast<const void*>(&component));
            if (numbers.empty() || (storage.GetBool(wasByField) && ImGui::IsAnyItemActive())) {
                storage.SetBool(wasByField, true);
                return {};
            }
            if (storage.GetBool(wasByField)) {
                storage.SetBool(wasByField, false);
            }
            return numbers;
        }

        /// Draws @p numbers as the generic inspector draws the fields they stand for, so a mark, a default mark and the help stay with each
        bool DrawInspectorNumbers(IComponent& component, Span<const InspectorNumber> numbers, ImGuiPropertyVisitor& visitor) {
            bool changed = false;
            // Ids of their own: a held item of the field by field view is never taken for the number drawn in its place
            ImGui::PushID("##numbers");
            for (const InspectorNumber& number : numbers) {
                float value = number.get(component);
                visitor.BeginField(FieldAttributes{});
                if (visitor.Visit(number.field, value)) {
                    number.set(component, value);
                    changed = true;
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
            if (_activeHelp != nullptr) {
                presentation.tooltip = _activeHelp->Of("srcRect");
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

        const bool _registeredSpriteRenderer = [] {
            RegisterComponentInspector<SpriteRendererComponent>(InspectSpriteRenderer);
            return true;
        }();

        // Action combo; noneLabel is shown when current is empty ("(none)" / "(any)"), showAdd adds a text field and
        // a button to register a new action
        bool ActionCombo(const char* label, StringView field, PoolString& current, const char* noneLabel, bool showAdd) {
            const auto& entries = ActionsLibrary::GetInstance().GetAll();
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

            if (showAdd) {
                static char newActionBuf[128] = {};
                ImGui::InputText("##new_action", newActionBuf, sizeof(newActionBuf));
                ImGui::SameLine();
                if (IconTextButton(ICON_LC_PLUS, "Add", "Add the name to the actions library")) {
                    if (newActionBuf[0] != '\0') {
                        ActionsLibrary::GetInstance().Add(PoolString::Intern(StringView(newActionBuf)));
                        newActionBuf[0] = '\0';
                    }
                }
            }

            return changed;
        }

        bool InspectClickable(ClickableComponent& c) {
            bool changed = ActionCombo("Action##clickable_action", "actionName", c._actionName, "(none)", true);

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

        const bool _registeredClickable = [] {
            RegisterComponentInspector<ClickableComponent>(InspectClickable);
            return true;
        }();

        bool InspectChangeToRandomColor(ChangeToRandomColorDebugComponent& c) {
            return ActionCombo("Filter##random_color_filter", "actionFilter", c._actionFilter, "(any)", false);
        }

        const bool _registeredChangeToRandomColor = [] {
            RegisterComponentInspector<ChangeToRandomColorDebugComponent>(InspectChangeToRandomColor);
            return true;
        }();

    }  // namespace

    void RegisterComponentInspector(uint64_t typeHash, InspectorFunc func) {
        GetRegistry()[typeHash] = eastl::move(func);
    }

    void ShowFieldHelp(StringView field) {
        if (_activeHelp != nullptr) {
            WrappedItemTooltip(_activeHelp->Of(field));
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
                // The visitor writes the fields past the setters, and the place of the node is cached from these two
                if (changed && (component->Cast<TransformComponent>() != nullptr || component->Cast<RectComponent>() != nullptr)) {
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
