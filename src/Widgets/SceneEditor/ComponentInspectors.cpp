#include "ComponentInspectors.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Input/ActionsLibrary.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Scene/Components/ChangeToRandomColorDebugComponent.h>
#include <BECore/Scene/Components/ClickableComponent.h>
#include <BECore/Scene/Components/SpriteRendererComponent.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Widgets/PanelAssets/SingleFieldVisitor.h>
#include <EASTL/unordered_map.h>
#include <Widgets/AssetBrowser/AssetDrag.h>
#include <Widgets/EditorLayout/EditorControls.h>
#include <Widgets/Feedback/AgentChanges.h>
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

        constexpr Array<StringView, 3> kSpriteOwnedFields{"spriteId", "texturePath", "srcRect"};
        constexpr Array<StringView, 1> kClickableOwnedFields{"actionName"};
        constexpr Array<StringView, 1> kRandomColorOwnedFields{"actionFilter"};

        struct CustomInspector {
            InspectorFunc draw;
            /// The fields `draw` stands for; empty: the whole component
            Span<const StringView> ownedFields;
        };

        HashMap<uint64_t, CustomInspector>& GetRegistry() {
            static HashMap<uint64_t, CustomInspector> reg;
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

        /// The marks of the fields no control of the inspector marks where it stands, a line each, flashing with its field; @p needsLine says which those are
        void DrawMarkLines(const ComponentTouches& touches, FunctionRef<bool(StringView field)> needsLine) {
            if (touches.changes != nullptr) {
                touches.changes->ForEachFieldChange(touches.nodeId, touches.component, touches.index, [needsLine](const AgentChangeRow& row) {
                    if (needsLine(AgentTopField(row.field))) {
                        DrawPendingMark(row, row.field);
                    }
                });
            }
            touches.highlights.ForEachMark(
                touches.nodeId, touches.component,
                [&touches, needsLine](StringView field, const ControlClient& client) {
                    bool pending = false;
                    if (touches.changes != nullptr) {
                        touches.changes->ForEachFieldChange(touches.nodeId, touches.component, touches.index,
                                                            [&pending, field](const AgentChangeRow& row) { pending = pending || AgentTopField(row.field) == field; });
                    }
                    // A field with a pending change has its line above
                    if (pending || !needsLine(field)) {
                        return;
                    }
                    DrawTouchMark(client, field, field);
                    FillItemWithTouchFlash(touches.highlights.FieldAlpha(touches.nodeId, touches.component, field, touches.index));
                },
                touches.index);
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

        /// The fields of @p component that @p visitor shows; a component that caches what they hold is told of a write, which goes past its setters
        bool DrawReflectedFields(IComponent& component, IPropertyVisitor& visitor) {
            const bool changed = component.AcceptPropertyVisitor(visitor);
            if (changed && component.WantsInspectorWrites()) {
                component.OnPropertyWritten({});
            }
            return changed;
        }

        /// Whether a custom inspector stands for @p field: every field when it names none
        bool IsOwned(const CustomInspector& inspector, StringView field) {
            return inspector.ownedFields.empty() || eastl::find(inspector.ownedFields.begin(), inspector.ownedFields.end(), field) != inspector.ownedFields.end();
        }

        /// The differences of the fields of a custom inspector, which draws none of them itself, a line each; the field whose arrow was clicked, or empty
        StringView DrawDifferenceLines(Span<const ComponentFieldDifference> differences, const CustomInspector& inspector) {
            StringView clicked;
            for (const ComponentFieldDifference& difference : differences) {
                if (!IsOwned(inspector, difference.field)) {
                    continue;
                }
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

        /// The help of a field of the inspected component; null with none
        const char* FieldHelpText(StringView field) {
            return activeHelp != nullptr ? activeHelp->Of(field) : nullptr;
        }

        bool DrawSourceRectNumber(StringView name, const char* id, float& value, float width) {
            FieldPresentation::Presentation presentation = FieldPresentation::Describe(FieldAttributes{}, FieldPresentation::NumberKind::Float);
            presentation.speed = kSourceRectDragSpeed;
            if (activeHelp != nullptr) {
                presentation.tooltip = activeHelp->Of("srcRect");
            }
            ImGui::SetNextItemWidth(width);
            return DrawNumber(name, id, presentation, value, ImGuiDataType_Float, {.part = true});
        }

        bool InspectSpriteRenderer(SpriteRendererComponent& s) {
            bool changed = false;

            const char* const spriteLabel = BeginNamedLabel("##Sprite##sprite_id", FieldHelpText("spriteId"));
            const float spriteWidth = ImGui::CalcItemWidth();
            if (const Optional<PoolString> picked = DrawSpritePicker("sprite_id_pick", s._spriteId.ToStringView())) {
                s._spriteId = *picked;
                s.ReloadTexture();
                changed = true;
            }
            ShowFieldHelp("spriteId");
            ContinueFieldAfterPicker(spriteWidth);
            DrawPickedValue(spriteLabel, s._spriteId.ToStringView());
            ShowFieldHelp("spriteId");

            ImGui::Separator();

            // Texture path and srcRect are read-only while a sprite ID is set
            const bool lockedBySprite = !s._spriteId.Empty();
            if (lockedBySprite) {
                ImGui::BeginDisabled();
            }

            const char* const textureLabel = BeginNamedLabel("##Texture##sprite_texture", FieldHelpText("texturePath"));
            const float textureWidth = ImGui::CalcItemWidth();
            if (const Optional<PoolString> picked = DrawAssetPicker("sprite_texture_pick", AssetKind::Texture, s._texturePath.ToStringView())) {
                s._texturePath = *picked;
                s.ReloadTexture();
                changed = true;
            }
            ShowFieldHelp("texturePath");
            ContinueFieldAfterPicker(textureWidth);
            DrawPickedValue(textureLabel, s._texturePath.ToStringView());
            if (const Optional<AssetDragPayload> dropped = AcceptAssetDrop(AssetKind::Texture)) {
                s._texturePath = PoolString::Intern(StringView(dropped->path));
                s.ReloadTexture();
                changed = true;
            }
            ShowFieldHelp("texturePath");

            // Two rows of two parts: in the value column with names on the left, under the title elsewhere
            const bool namesOnLeft = AreNamesOnLeft();
            const float spacing = namesOnLeft ? ImGui::GetStyle().ItemInnerSpacing.x : ImGui::GetStyle().ItemSpacing.x;
            if (namesOnLeft) {
                BeginNamedValue("Source Rect", 0.0f, FieldHelpText("srcRect"));
            } else {
                ImGui::TextUnformatted("Source Rect:");
                ShowFieldHelp("srcRect");
            }
            float partWidth = kSourceRectFieldWidth;
            if (namesOnLeft) {
                // Of the row with the wider letters, so neither passes the end of the line
                const float letters = eastl::max(ImGui::CalcTextSize("x").x + ImGui::CalcTextSize("y").x, ImGui::CalcTextSize("w").x + ImGui::CalcTextSize("h").x);
                partWidth = eastl::max((ImGui::CalcItemWidth() - letters - 3.0f * spacing) * 0.5f, ImGui::GetFrameHeight());
            }

            changed |= DrawSourceRectNumber("x", "srcRect_x", s._srcRect.x, partWidth);
            ImGui::SameLine(0.0f, spacing);
            changed |= DrawSourceRectNumber("y", "srcRect_y", s._srcRect.y, partWidth);
            if (namesOnLeft) {
                BeginNamedValue({});
            }
            changed |= DrawSourceRectNumber("w", "srcRect_w", s._srcRect.w, partWidth);
            ImGui::SameLine(0.0f, spacing);
            changed |= DrawSourceRectNumber("h", "srcRect_h", s._srcRect.h, partWidth);

            if (lockedBySprite) {
                ImGui::EndDisabled();
            }

            return changed;
        }

        // Action combo under `hidden` (BeginNamedLabel); noneLabel is shown when current is empty ("(none)" / "(any)"), a draft adds
        // a text field for it and a button to register a new action
        bool ActionCombo(const char* hidden, StringView field, PoolString& current, const char* noneLabel, NewActionDraft* draft) {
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
            if (ImGui::BeginCombo(BeginNamedLabel(hidden, FieldHelpText(field)), preview)) {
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
                if (AreNamesOnLeft()) {
                    // Under the combo, short of the button that follows
                    const ImGuiStyle& style = ImGui::GetStyle();
                    const float button = ImGui::CalcTextSize(ICON_LC_PLUS " Add").x + 2.0f * style.FramePadding.x + style.ItemSpacing.x;
                    BeginNamedValue({}, button);
                }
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
            return ActionCombo("##Action##clickable_action", "actionName", c._actionName, "(none)", &draft);
        }

        bool InspectChangeToRandomColor(ChangeToRandomColorDebugComponent& c) {
            return ActionCombo("##Filter##random_color_filter", "actionFilter", c._actionFilter, "(any)", nullptr);
        }

        const bool kInspectorsRegistered = [] {
            RegisterComponentInspector<SpriteRendererComponent>(InspectSpriteRenderer, kSpriteOwnedFields);
            RegisterComponentInspector<ClickableComponent>([draft = NewActionDraft{}](ClickableComponent& c) mutable { return InspectClickable(c, draft); }, kClickableOwnedFields);
            RegisterComponentInspector<ChangeToRandomColorDebugComponent>(InspectChangeToRandomColor, kRandomColorOwnedFields);
            return true;
        }();

    }  // namespace

    void RegisterComponentInspector(uint64_t typeHash, InspectorFunc func, Span<const StringView> ownedFields) {
        GetRegistry()[typeHash] = CustomInspector{eastl::move(func), ownedFields};
    }

    void ShowFieldHelp(StringView field) {
        if (activeHelp != nullptr) {
            WrappedItemTooltip(activeHelp->Of(field));
        }
    }

    bool RenderComponentInspector(IComponent* component, const ComponentTouches* touches, ComponentBaseline* baseline, FieldTooltips* tooltips, const ReferenceHost* references) {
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
            CustomInspector& custom = it->second;
            if (touches) {
                DrawMarkLines(*touches, [&custom](StringView field) { return IsOwned(custom, field); });
            }
            reset = DrawDifferenceLines(differences, custom);
            changed = custom.draw(component);
            if (changed && touches) {
                if (custom.ownedFields.empty()) {
                    touches->highlights.DismissComponent(touches->nodeId, touches->component, touches->index);
                }
                for (const StringView field : custom.ownedFields) {
                    touches->highlights.Dismiss(touches->nodeId, touches->component, field, touches->index);
                }
            }
            if (!custom.ownedFields.empty()) {
                ImGuiPropertyVisitor visitor(touches, differences, helpOfComponent, references);
                SingleFieldVisitor rest(visitor, SingleFieldVisitor::AllBut{custom.ownedFields});
                changed |= DrawReflectedFields(*component, rest);
                if (reset.empty()) {
                    reset = visitor.ResetRequest();
                }
            }
        } else {
            ImGuiPropertyVisitor visitor(touches, differences, helpOfComponent, references);
            if (const Span<const InspectorNumber> numbers = ChooseNumbers(*component); !numbers.empty()) {
                if (touches) {
                    DrawMarkLines(*touches,
                                  [numbers](StringView field) { return eastl::none_of(numbers.begin(), numbers.end(), [field](const InspectorNumber& number) { return number.field == field; }); });
                }
                changed = DrawInspectorNumbers(*component, numbers, visitor);
            } else {
                changed = DrawReflectedFields(*component, visitor);
            }
            reset = visitor.ResetRequest();
        }

        // After the inspector has run, which reads the differences and may hold references into the fields
        if (!reset.empty() && baseline->Reset(*component, reset)) {
            changed = true;
            if (touches) {
                touches->highlights.Dismiss(touches->nodeId, touches->component, reset, touches->index);
            }
        }
        return changed;
    }

}  // namespace BECore
