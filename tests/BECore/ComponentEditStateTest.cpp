// The state of a component before an edit, the fields that differ after it, and both sides written back (Edit/ComponentEditState, ComponentEditCommand).

#include "ComponentEditStateTest.h"

#include <BECore/Edit/ComponentEditCommand.h>
#include <BECore/Edit/ComponentEditState.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UITextComponent.h>
#include <BECore/UI/UIThemes.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ComponentEditStateTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    String EditProbeComponent::Held() const {
        return "{} {} {} {}"_format(number, serial, secret, IsEnabled());
    }

    void EditProbeComponent::OnPropertyWritten(StringView field) {
        written.emplace_back(field.data(), field.size());
        heldAtWrite.push_back(Held());
    }

    namespace {

        class ComponentEditStateTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            /// The change @p edit makes to @p component, as a command
            template <typename TEdit>
            UniquePtr<ComponentEditCommand> Record(IComponent& component, TEdit&& edit) {
                _state.Capture(component);
                edit();
                return MakeUnique<ComponentEditCommand>(ComponentAddress{1, 0, component.GetTypeMeta().typeName}, _state.Diff(component));
            }

            /// A panel with a text on it, under the root of the canvas
            void BuildCanvas() {
                _panel = _canvas->GetRoot().AddChild("Panel"_intern);
                _label = _panel->AddChild("Label"_intern);
                _label->AddComponent<UITextComponent>().text = "hello";
                _panel->color = UIColor{10, 20, 30, 255};
                _panel->style.rect.x = UILength::Px(5.0f);
            }

            [[nodiscard]] UITextComponent& Text() {
                return Require(_label->GetComponent<UITextComponent>());
            }

            ComponentEditState _state;
            IntrusivePtr<EditProbeComponent> _probe = New<EditProbeComponent>();
            IntrusivePtr<UICanvasComponent> _canvas = New<UICanvasComponent>();
            IntrusivePtr<UIElement> _panel;
            IntrusivePtr<UIElement> _label;
        };

        /// The changed fields by name, those of an element behind its path and UI component
        String Changed(const ComponentEditCommand& command) {
            String names;
            for (const EditedField& change : command.GetEdit().fields) {
                if (!names.empty()) {
                    names += ' ';
                }
                if (change.element) {
                    for (const uint32_t index : command.GetEdit().elements[*change.element].path) {
                        names += "{}/"_format(index);
                    }
                    names.append(change.part.data(), change.part.size());
                    names += ':';
                }
                names.append(change.field->name.data(), change.field->name.size());
            }
            return names;
        }

    }  // namespace

    TEST_F(ComponentEditStateTest, EveryKindOfFieldGoesBackAndForthExactly) {
        EditProbeComponent& probe = *_probe;
        probe.items.push_back(New<EditProbeItem>());
        probe.items.back()->id = 11;
        const float third = 16777215.0f / 3.0f;
        const String odd = " two\nlines\t\"quoted\" <&> ";

        const auto command = Record(probe, [&] {
            probe.number = 1234567890123;
            probe.speed = third;
            probe.title = odd;
            probe.tag = "enemy"_intern;
            probe.mode = EditProbeMode::Fast;
            probe.tint = UIColor::FromToken("accent"_intern);
            probe.values.clear();
            probe.unset = 0;
            probe.set.reset();
            probe.inner.count = 9;
            probe.inner.note = "inside";
            probe.items.back()->id = 12;
            probe.secret = 2;
            probe.serial = 2;
        });

        EXPECT_EQ(Changed(*command), "number speed title tag mode tint values unset set inner items secret serial");
        ASSERT_TRUE(command->Apply(probe, EditSide::Before));
        EXPECT_EQ(probe.number, -5);
        EXPECT_EQ(probe.speed, 0.1f);
        EXPECT_EQ(probe.title, "probe");
        EXPECT_TRUE(probe.tag.Empty());
        EXPECT_EQ(probe.mode, EditProbeMode::Slow);
        EXPECT_FALSE(probe.tint.HasToken());
        EXPECT_EQ(probe.tint, UIColor(1, 2, 3, 4));
        EXPECT_EQ(probe.values, (Vector<int32_t>{3, 4}));
        EXPECT_FALSE(probe.unset.has_value());
        EXPECT_EQ(probe.set, 7);
        EXPECT_EQ(probe.inner.count, 2);
        EXPECT_EQ(probe.inner.note, "");
        EXPECT_EQ(At(probe.items, 0)->id, 11);
        EXPECT_EQ(probe.secret, 1);
        EXPECT_EQ(probe.serial, 1);

        ASSERT_TRUE(command->Apply(probe, EditSide::After));
        EXPECT_EQ(probe.number, 1234567890123);
        EXPECT_EQ(probe.speed, third);
        EXPECT_EQ(probe.title, odd);
        EXPECT_EQ(probe.tag, "enemy"_intern);
        EXPECT_EQ(probe.mode, EditProbeMode::Fast);
        EXPECT_EQ(probe.tint.token, "accent"_intern);
        EXPECT_TRUE(probe.values.empty());
        EXPECT_EQ(probe.unset, 0);
        EXPECT_FALSE(probe.set.has_value());
        EXPECT_EQ(probe.inner.count, 9);
        EXPECT_EQ(probe.inner.note, "inside");
        EXPECT_EQ(At(probe.items, 0)->id, 12);
    }

    TEST_F(ComponentEditStateTest, HooksRunAfterAllValuesAndTheFlagGoesThroughItsSetter) {
        EditProbeComponent& probe = *_probe;
        const auto command = Record(probe, [&] {
            probe.number = 8;
            probe.serial = 2;
            probe.SetEnabled(false);
        });
        probe.written.clear();
        probe.heldAtWrite.clear();
        probe.enabledChanges = 0;

        ASSERT_TRUE(command->Apply(probe, EditSide::Before));

        EXPECT_TRUE(probe.IsEnabled());
        EXPECT_EQ(probe.enabledChanges, 1);
        EXPECT_EQ(probe.written, (Vector<String>{"number", "serial", "enabled"}));
        const String restored = probe.Held();
        EXPECT_EQ(probe.heldAtWrite, (Vector<String>{restored, restored, restored}));
    }

    TEST_F(ComponentEditStateTest, ACaptureSeesWhatChangedSinceTheLastOneOnly) {
        _state.Capture(*_probe);
        _probe->number = 8;
        _state.Capture(*_probe);
        _probe->serial = 2;

        const ComponentEditCommand second({1, 0, _probe->GetTypeMeta().typeName}, _state.Diff(*_probe));
        EXPECT_EQ(Changed(second), "serial");
        ASSERT_TRUE(second.Apply(*_probe, EditSide::Before));
        EXPECT_EQ(_probe->number, 8);

        // The same slots capture another component: a text must not stay from the one before
        const IntrusivePtr<EditProbeComponent> other = New<EditProbeComponent>();
        other->number = 100;
        const auto command = Record(*other, [&] { other->number = 101; });
        ASSERT_TRUE(command->Apply(*other, EditSide::Before));
        EXPECT_EQ(other->number, 100);
    }

    TEST_F(ComponentEditStateTest, ElementsOfACanvasAreWrittenInPlaceAndTheCanvasIsTold) {
        BuildCanvas();
        const auto command = Record(*_canvas, [&] {
            _canvas->GetRoot().children.front()->color = UIColor::FromToken("accent"_intern);
            _panel->style.rect.x = UILength::Percent(33.333332f);
            Text().text = "bye";
        });

        EXPECT_EQ(Changed(*command), "0/:style 0/:color 0/0/UITextComponent:text");
        ASSERT_EQ(command->GetEdit().elements.size(), 2u);
        const EditedElement& panel = command->GetEdit().elements[0];
        EXPECT_NE(panel.rectBefore, panel.rectAfter);
        EXPECT_EQ(command->GetEdit().elements[1].rectBefore, command->GetEdit().elements[1].rectAfter);
        EXPECT_FALSE(command->GetEdit().elementTreeChanged);

        _canvas->GetLayout().Update({800.0f, 600.0f});
        _panel->ResolveTheme(CoreManager::GetUIThemes());
        ASSERT_TRUE(command->Apply(*_canvas, EditSide::Before));

        EXPECT_EQ(_canvas->GetRoot().children.front(), _panel);
        EXPECT_EQ(_panel->color, UIColor(10, 20, 30, 255));
        EXPECT_EQ(_panel->style.rect.x, UILength::Px(5.0f));
        EXPECT_EQ(Text().text, "hello");
        EXPECT_FALSE(_canvas->GetLayout().IsValid());
        EXPECT_TRUE(_panel->IsThemeStale(CoreManager::GetUIThemes().GetVersion()));

        ASSERT_TRUE(command->Apply(*_canvas, EditSide::After));
        EXPECT_EQ(_panel->color.token, "accent"_intern);
        EXPECT_EQ(_panel->style.rect.x, UILength::Percent(33.333332f));
        EXPECT_EQ(Text().text, "bye");
    }

    TEST_F(ComponentEditStateTest, AFlatStyleGoesBackToItsDefaults) {
        BuildCanvas();
        UITextComponent& text = Text();
        const UIElementStyle style = _label->style;
        const UIBoxStyle box = _label->box;
        const UITextEffects effects = text.textEffects;

        // The attributes of these are written only away from their defaults, so the text of the side to go back to names none of them
        const auto command = Record(*_canvas, [&] {
            _label->style.visible = false;
            _label->style.rect.x = UILength::Px(10.0f);
            _label->style.rect.anchorMin = Vec2{0.5f, 0.5f};
            _label->box.cornerRadius = UICorners::Uniform(4.0f);
            _label->box.borderColor = UIColor::FromToken("accent"_intern);
            _label->box.shadow.blur = 2.0f;
            _label->box.shadowColorToken = "accent"_intern;
            text.textEffects.outlineWidth = 2.0f;
            text.textEffects.shadowOffsetX = 3.0f;
        });
        const UIElementStyle editedStyle = _label->style;
        const UIBoxStyle editedBox = _label->box;
        const UITextEffects editedEffects = text.textEffects;

        ASSERT_TRUE(command->Apply(*_canvas, EditSide::Before));
        EXPECT_TRUE(_label->style == style);
        EXPECT_TRUE(_label->box == box);
        EXPECT_TRUE(text.textEffects == effects);

        ASSERT_TRUE(command->Apply(*_canvas, EditSide::After));
        EXPECT_TRUE(_label->style == editedStyle);
        EXPECT_TRUE(_label->box == editedBox);
        EXPECT_TRUE(text.textEffects == editedEffects);
    }

    TEST_F(ComponentEditStateTest, AChangedElementTreeIsReportedAndOnlyTheElementsThatStayedHaveChanges) {
        BuildCanvas();
        const auto added = Record(*_canvas, [&] {
            _panel->AddChild("New"_intern);
            Text().text = "bye";
        });
        EXPECT_TRUE(added->GetEdit().elementTreeChanged);
        EXPECT_EQ(Changed(*added), "0/0/UITextComponent:text");

        const auto replaced = Record(*_canvas, [&] {
            // As many elements as before, one of them another, which the edit of its name must not be taken for
            _panel->children.pop_back();
            _panel->AddChild("Other"_intern);
        });
        EXPECT_TRUE(replaced->GetEdit().elementTreeChanged);
        EXPECT_EQ(Changed(*replaced), "");

        const auto component = Record(*_canvas, [&] { _label->components.clear(); });
        EXPECT_TRUE(component->GetEdit().elementTreeChanged);
        EXPECT_EQ(Changed(*component), "");
    }

    TEST_F(ComponentEditStateTest, ACommandThatFindsNoPlaceForAChangeSaysSoAndWritesTheRest) {
        BuildCanvas();
        const auto command = Record(*_canvas, [&] {
            _panel->opacity = 0.5f;
            _label->opacity = 0.25f;
        });
        _label->name = "Renamed"_intern;

        EXPECT_FALSE(command->Apply(*_canvas, EditSide::Before));
        EXPECT_EQ(_panel->opacity, 1.0f);
        EXPECT_EQ(_label->opacity, 0.25f) << "an element of another name is not the one";

        EXPECT_FALSE(command->Apply(*_probe, EditSide::Before)) << "a component of another class";
    }

    TEST_F(ComponentEditStateTest, MergedCommandsGoFromTheFirstStateToTheLastThroughARename) {
        BuildCanvas();
        CommandHistory history;
        const auto push = [&](auto&& edit) {
            EditStep step{"edit", "canvas", {}};
            step.commands.push_back(Record(*_canvas, edit));
            history.Push(eastl::move(step));
        };
        const auto apply = [&](IEditCommand& command, EditSide side) { return static_cast<ComponentEditCommand&>(command).Apply(*_canvas, side); };

        push([&] { _panel->opacity = 0.5f; });
        push([&] { _panel->name = "Board"_intern; });
        push([&] {
            _panel->opacity = 0.25f;
            _panel->style.rect.x = UILength::Px(9.0f);
        });
        ASSERT_EQ(history.GetStepCount(), 1u);

        EXPECT_EQ(history.Undo(apply), EditResult::Applied);
        EXPECT_EQ(_panel->name, "Panel"_intern);
        EXPECT_EQ(_panel->opacity, 1.0f);
        EXPECT_EQ(_panel->style.rect.x, UILength::Px(5.0f));
        EXPECT_EQ(history.Redo(apply), EditResult::Applied);
        EXPECT_EQ(_panel->name, "Board"_intern);
        EXPECT_EQ(_panel->opacity, 0.25f);
        EXPECT_EQ(_panel->style.rect.x, UILength::Px(9.0f));

        history.Clear();
        push([&] { _panel->opacity = 0.75f; });
        push([&] { _panel->opacity = 0.25f; });
        EXPECT_EQ(history.GetStepCount(), 0u) << "a gesture that ends where it began is no step";
    }

    TEST_F(ComponentEditStateTest, ASecondCaptureOfAnUnchangedComponentAllocatesNothing) {
        BuildCanvas();
        _probe->title = "a title that no small string holds inside itself";
        _probe->tint = UIColor::FromToken("accent"_intern);
        ComponentEditState probe;
        probe.Capture(*_probe);
        _state.Capture(*_canvas);

        ExpectNoAllocations([&] {
            probe.Capture(*_probe);
            _state.Capture(*_canvas);
            static_cast<void>(_state.Diff(*_canvas));
        });
    }

}  // namespace BECore::Tests
