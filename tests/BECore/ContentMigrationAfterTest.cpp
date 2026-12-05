#include <BECore/Input/UIInput.h>
#include <BECore/Scene/Components/QuadRendererComponent.h>
#include <BECore/Scene/NodeBox.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIControl.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UISegmented.h>
#include <BECore/UI/UISliderComponent.h>
#include <BECore/UI/UIToggleComponent.h>
#include <BECore/UI/UIVars.h>
#include <Common/MigrationTwin.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/UILayoutMatrix.h>
#include <cstdio>
#include <gtest/gtest.h>
#include <map>
#include <set>

namespace BECore::Tests {

    using namespace MigrationTwin;

    /*
     * The final form of the content that the migration steps 1 to 4 (`tools/migrate/steps/s0001..s0004`) write: a button, a segment, a toggle, a slider, a text, a picture and the
     * header of a dropdown are an element with components. Every `<case>.after.xml` of `tools/migrate/tests/fixtures/ui_button/`, `ui_group/`, `ui_value/` and `ui_text/` is loaded into canvases on a
     * `RecordingRenderer` and the test checks the composed form on its own:
     *   - the layout validator finds nothing on the size matrix but what `kExpectedIssues` names (the touch size is not checked there), and every control of the case has a rect at
     *     two output sizes;
     *   - `ui_tree` answers every named control with the fields its fixture says (`text`, `icon`, `action`, `value`, `tooltip`, `bind`, `checked`, the range of a slider,
     *     `disabled`), a toggle with its variable unset and on;
     *   - a click emits the `ActionEvent` the fixture says (a toggle: the value it flips to, from the caption, the switch and the row; a slider: the value under the pointer), and
     *     nothing when the control is `disabled` by itself or by its group (one that is not a member of a `UISegmented`), nor when the click is on no control.
     * Nothing here builds the class that a fixture's `.before.xml` names (`UIButton`, `UIToggle`, `UISlider`), so none of them has to exist: the pairs are held by the pytest of each step
     * (`tools/migrate/tests/`) and the composed controls by their component tests (`UIToggleComponentTest`, `UISliderComponentTest`, `UIComposedButtonScreenTest`), which hold the
     * geometry and the draw. A test that compared a migrated screen with the class's draw would need the class.
     *
     * A fixture that still holds an element of a type a later step rewrites (the old header of a `UIDropdown`, a `UILabel`, a `UIImage`) is not loaded here (`kSkipped`): the
     * `ui_text/` fixtures (step 4, 4 to 5) are those shapes in their final form. The ones with no control to click (labels, pictures) are loaded for the validator and the draw
     * only; `picture_under_clicker` has a test of its own, which holds that a picture under a clicker keeps its colour in every state.
     */

    namespace {

        CORE_ENUM(Kind, uint8_t, Button, Toggle, Slider)

        /// A named control of a fixture and what the test expects of it; a button's click emits `action=value`, a toggle's `action=on` (variable unset) or `action=off` (variable on)
        struct Control {
            const char* name;
            Kind kind;
            const char* action;
            const char* value = "";    // the clicker's value (a button)
            const char* text = "";     // `text` of `ui_tree`: the caption, expanded
            const char* icon = "";     // the sprite
            const char* tooltip = "";  // expanded
            const char* bind = "";
            bool disabled = false;
            const char* on = "true";  // a toggle's onValue
            const char* off = "false";
            const char* range = "";   // a slider: "min..max step s"
            const char* middle = "";  // a slider: the value of a press in the middle of its rect
        };

        Control Button(const char* name, const char* action, const char* value = "", const char* text = "", const char* icon = "", const char* tooltip = "", bool disabled = false) {
            return {name, Kind::Button, action, value, text, icon, tooltip, "", disabled};
        }

        Control Toggle(const char* name, const char* bind, const char* action, const char* text, bool disabled = false, const char* on = "true", const char* off = "false") {
            return {name, Kind::Toggle, action, "", text, "", "", bind, disabled, on, off};
        }

        Control Slider(const char* name, const char* bind, const char* action, const char* range, const char* middle, bool disabled = false) {
            Control control{name, Kind::Slider, action, "", "", "", "", bind, disabled};
            control.range = range;
            control.middle = middle;
            return control;
        }

        struct Expectation {
            const char* folder;
            const char* name;
            Vector<Control> controls;
        };

        /// The controls of every fixture that is loaded. An element without a name (some cases have one on purpose) cannot be told from another in `ui_tree` and is not listed
        const Vector<Expectation>& Expectations() {
            static const Vector<Expectation> all = {
                {"ui_button", "blocker", {Button("Shield", ""), Button("Corner", "")}},
                {"ui_button", "disabled_tooltip", {Button("Buy", "Buy", "sword", "Buy ", "", "{#shop.tip}: {price} & more", true)}},
                {"ui_button", "icon_attributes_without_icon", {Button("Empty", "Go", "", "Go"), Button("Stray", "Stop", "", "Stop")}},
                {"ui_button",
                 "icon_only",
                 {Button("Settings", "Settings", "", "", "icons.settings", "{#tip.settings}"), Button("Sized", "Play", "", "", "icons.play"), Button("Tinted", "Gear", "1", "", "icons.gear"),
                  Button("Tokened", "Gear", "2", "", "icons.gear"), Button("Off", "Stop", "", "", "icons.stop", "", true)}},
                {"ui_button",
                 "icon_text",
                 {Button("Play", "Play", "easy", "Play", "icons.play", "{#tip.play}: {level}"), Button("Off", "Stop", "", "Stop", "icons.stop", "", true),
                  Button("Styled", "Gear", "", "A long caption for the rest", "icons.gear"), Button("Narrow", "Play", "", "Narrow caption", "icons.play")}},
                {"ui_button",
                 "long_caption",
                 {Button("Ellipsis", "Go", "", "A caption far too long for its rect"), Button("Shrunk", "Go", "", "A caption far too long for its rect"),
                  Button("Wrapped", "Go", "", "A caption far too long for its rect")}},
                {"ui_button", "mahjong_hand_over_action", {Button("NextHand", "MahjongNextHand", "", "")}},
                {"ui_button", "mahjong_hints_button", {Button("HintButton", "MahjongHintAdvice", "", "hints.adviseButton")}},
                {"ui_button", "text_attributes", {Button("Left", "Go", "", "Left aligned"), Button("Styled", "Go", "", "He said \"go\""), Button("OnlyColor", "Go")}},
                {"ui_group", "segmented_icon", {Button("ModeGrid", "SetMode", "grid", "", "icons.grid", "{#tip.grid}"), Button("ModeList", "SetMode", "list", "List", "icons.list")}},
                {"ui_value", "already_composed", {Toggle("Sound", "soundOn", "SetSound", "Sound"), Slider("Volume", "volume", "SetVolume", "0..1 step 0", "0.5")}},
                {"ui_value", "mahjong_declare", {Button("Pass", "MahjongPass", "", "button.Pass"), Toggle("Declare", "declareNext", "MahjongDeclare", "button.Declare", false, "on", "off")}},
                {"ui_value", "slider_disabled", {Slider("Locked", "volume", "SetVolume", "0..1 step 0.1", "0.5", true), Toggle("LockedToggle", "a", "A", "Locked", true)}},
                {"ui_value", "slider_full", {Slider("Volume", "volume", "SetVolume", "0..10 step 0.5", "5"), Slider("Plain", "p", "P", "0..1 step 0", "0.5")}},
                {"ui_value",
                 "toggle_literal_color",
                 {Toggle("Dark", "a", "A", "Dark"), Toggle("Translucent", "b", "B", "Translucent"), Toggle("White", "c", "C", "White"), Toggle("Given", "d", "D", "Given"),
                  Toggle("Transparent", "e", "E", "Transparent")}},
                {"ui_value", "toggle_options", {Toggle("Declare", "declareNext", "Declare", "button.Declare", true, "on", "off")}},
                {"ui_value", "toggle_plain", {Toggle("Sound", "soundOn", "SetSound", "Sound")}},
                {"ui_value", "toggle_token_color", {Toggle("Themed", "a", "A", "Themed")}},
                // Texts, pictures and the header of a dropdown: no control to click here (the dropdown tests hold the options); loaded for the validator and the draw
                {"ui_text", "already_composed", {}},
                {"ui_text", "dropdown_mahjong", {}},
                {"ui_text", "dropdown_placeholder", {}},
                {"ui_text", "label_all_attributes", {}},
                {"ui_text", "label_no_attributes", {}},
                {"ui_text", "label_token_color", {}},
                {"ui_text", "nested", {}},
                {"ui_text", "picture", {}},
                {"ui_text", "picture_under_clicker", {}},
                {"ui_text", "scene_config", {}},
            };
            return all;
        }

        /// The cases that are not loaded, with the reason: each has an element of a type that a later step (step 4, 4 to 5) rewrites
        constexpr const char* kSkipped[] = {
            "ui_button/already_composed",            // a UISegmented with UIButton segments beside a composed button
            "ui_button/game_menu_hud",               // a UILabel
            "ui_button/mahjong_setup",               // UIButton and the old header of a UIDropdown
            "ui_button/with_children",               // a UILabel child
            "ui_group/already_composed",             // a UIDropdown with its old header
            "ui_group/dropdown_disabled_option",     // a UIDropdown
            "ui_group/dropdown_options",             // a UIDropdown
            "ui_group/mahjong_setup",                // a UIDropdown
            "ui_group/plain_button_beside_a_group",  // a UIButton and a UIDropdown
            "ui_group/segmented_plain",              // a UILabel
            "ui_value/beside_a_set",                 // a UILabel
        };

        /// The findings of the layout validator on the size matrix that a loaded case is meant to have, as "folder/case | kind | element | other": the fixture puts a control where
        /// a narrow output scales it off the canvas. The touch size is not checked (`minTouchSize` is 0 below): the fixtures are 56 unit controls on `Screen` canvases that scale
        /// below the minimum in a small window, and the minimum of real screens is held by the tests of those screens
        const Set<String> kExpectedIssues = {
            "ui_group/segmented_icon | OutsideCanvas | Mode | ",
            "ui_group/segmented_icon | OutsideCanvas |  | ",
            "ui_text/nested | OutsideCanvas | Badge | ",
            "ui_text/scene_config | OutsideCanvas | Score | ",
            "ui_text/scene_config | OutsideCanvas | Seed | ",
            "ui_value/toggle_literal_color | OutsideCanvas | Transparent | ",
            "ui_value/toggle_literal_color | OutsideCanvas | TransparentCaption | ",
            "ui_value/toggle_literal_color | OutsideCanvas | TransparentSwitch | ",
        };

        String Key(const char* folder, const char* name) {
            return Format("{}/{}", folder, name);
        }

        String Number(double value) {
            char buffer[32];
            std::snprintf(buffer, sizeof(buffer), "%g", value);
            return buffer;
        }

        /// What the test checks of one entry of `ui_tree`, as one line; @p checked is the state of a toggle
        String TreeLine(const char* type, const Control& control, bool checked) {
            String line = Format("type={}; text={}; icon={}; action={}; value={}; tooltip={}; bind={}; range={}; disabled={}", type, control.text, control.icon, control.action, control.value,
                                 control.tooltip, control.bind, control.range, control.disabled);
            if (control.kind == Kind::Toggle) {
                AppendFormat(line, "; checked={}", checked);
            }
            return line;
        }

        String TreeLineOf(JsonView element) {
            String range;
            if (const auto min = MemberOf(element, "minValue").AsDouble()) {
                range = Format("{}..{} step {}", Number(*min), Number(MemberOf(element, "maxValue").AsDouble().value_or(0.0)), Number(MemberOf(element, "step").AsDouble().value_or(0.0)));
            }
            // A slider has no `value` (its number is `sliderValue`), so its line carries an empty one, as a control with no clicker value
            String line =
                Format("type={}; text={}; icon={}; action={}; value={}; tooltip={}; bind={}; range={}; disabled={}", JsonText(element, "type"), JsonText(element, "text"), JsonText(element, "icon"),
                       JsonText(element, "action"), JsonText(element, "value"), JsonText(element, "tooltip"), JsonText(element, "bind"), range, JsonFlag(element, "disabled"));
            if (element.Find("checked")) {
                AppendFormat(line, "; checked={}", JsonFlag(element, "checked"));
            }
            return line;
        }

        /// The number of components of @p node and of the nodes below it; each one that sleeps is a failure
        size_t CountAwakeComponents(const SceneNode& node) {
            size_t count = 0;
            for (const auto& component : node.GetComponents()) {
                EXPECT_TRUE(component->IsEnabled()) << component->GetTypeMeta().typeName.data() << " on " << node.GetName().CStr();
                ++count;
            }
            for (const auto& child : node.GetChildren()) {
                count += CountAwakeComponents(*child);
            }
            return count;
        }

    }  // namespace

    /// What the composed-screen cases share: loading a case into scenes and looking at it
    class ContentMigrationAfterFixture : public Fixture {
    protected:
        void LoadCase(const String& xml) {
            ASSERT_TRUE(Load(xml));
            const Vector<String> sceneNames = SceneNames(xml);  // a node file is put into a scene of its own, a SceneConfig names its scenes
            ASSERT_FALSE(sceneNames.empty());
            _scene = _manager->GetSceneByName(PoolString::Intern(sceneNames.front().c_str()));
            ASSERT_NE(_scene, nullptr);
            _manager->SetActiveScene(PoolString::Intern(sceneNames.front().c_str()));
            _canvases = CanvasesOf(*_scene);
            ShowEverything(*_scene, _canvases);
            Draw(kLargeWidth, kLargeHeight);
        }

        /// The first element of that name in the scene and the canvas it is in
        UIElement* Find(const String& name, const UICanvasComponent** canvas = nullptr) {
            for (const CanvasRef& ref : _canvases) {
                UIElement* found = nullptr;
                WalkElements(ref.canvas->GetRoot(), [&](UIElement& element) {
                    if (found == nullptr && name == element.name.CStr()) {
                        found = &element;
                    }
                });
                if (found != nullptr) {
                    if (canvas != nullptr) {
                        *canvas = ref.canvas.Get();
                    }
                    return found;
                }
            }
            return nullptr;
        }

        /// What the layout validator finds on the size matrix, as "kind | element | other" (the case of the matrix is dropped: a finding is named by what it is about)
        Set<String> ValidatorFindings() {
            Set<String> findings;
            UILayoutValidatorOptions options;
            options.minTouchSize = 0.0f;
            UILayoutContext context;
            context.sceneViewWidth = _scene->GetViewWidth();
            context.sceneViewHeight = _scene->GetViewHeight();
            for (const CanvasRef& ref : _canvases) {
                for (const UIMatrixFailure& failure : ValidateOnMatrix(ref.canvas->GetLayout(), options, context)) {
                    for (const UILayoutIssue& issue : failure.issues) {
                        findings.insert(Format("{} | {} | {}", EnumUtils<UILayoutIssueKind>::ToString(issue.kind), issue.element.CStr(), issue.other.CStr()));
                    }
                }
            }
            return findings;
        }

        /// The tree answer of every named element, by name (the first of a name wins)
        Map<String, String> Tree() {
            Map<String, String> lines;
            const ControlReply reply = CallTree();
            for (const JsonView canvas : Canvases(reply, kNodeSceneName).Items()) {
                Set<String> seen;
                CollectTree(canvas, "", seen, lines, TreeLineOf);
            }
            Map<String, String> byName;
            for (const auto& [key, line] : lines) {
                byName.emplace(key.substr(key.find('|') + 1), line);
            }
            return byName;
        }

        /// A click at the centre of @p element, then the pointer is parked; the actions that went out
        Vector<String> ClickOn(const UICanvasComponent& canvas, const UIElement& element) {
            const Vector<String> emitted = Click(OutputCenter(canvas, element));
            Park();
            Draw(kLargeWidth, kLargeHeight);
            return emitted;
        }

        void CheckControl(const String& label, const Control& control, const Map<String, String>& tree) {
            const UICanvasComponent* canvas = nullptr;
            UIElement* element = Find(control.name, &canvas);
            ASSERT_NE(element, nullptr) << label << ": no element " << control.name;
            EXPECT_FALSE(element->rect.IsEmpty()) << label << " " << control.name << " has no rect";

            const auto line = tree.find(control.name);
            ASSERT_NE(line, tree.end()) << label << ": ui_tree does not list " << control.name;
            EXPECT_EQ(line->second, TreeLine("UIElement", control, false)) << label << " " << control.name << " in ui_tree";

            const String action = control.action;
            const String expected = control.disabled || action.empty() ? String()
                                                                       : Format("{}={}", action,
                                                                                control.kind == Kind::Toggle   ? control.on
                                                                                : control.kind == Kind::Slider ? control.middle
                                                                                                               : control.value);
            const auto emitted = [&](const Vector<String>& actions) { return actions.empty() ? String() : actions.front(); };

            Vector<const UIElement*> targets{element};
            if (control.kind == Kind::Toggle) {
                for (const char* suffix : {"Caption", "Switch"}) {
                    if (const UIElement* part = Find(Format("{}{}", control.name, suffix)); part != nullptr && !part->rect.IsEmpty()) {
                        targets.push_back(part);
                    }
                }
            }
            for (const UIElement* target : targets) {
                const Vector<String> actions = ClickOn(*canvas, *target);
                EXPECT_LE(actions.size(), 1u) << label << " a click on " << target->name.CStr() << " emitted more than one action";
                EXPECT_EQ(emitted(actions), expected) << label << " a click on " << target->name.CStr();
            }

            EXPECT_TRUE(Click({kOutside, kOutside}).empty()) << label << " a click on nothing emitted an action";

            if (control.kind == Kind::Toggle) {
                CoreManager::GetUIVars().Set(PoolString::Intern(control.bind), control.on);
                Draw(kLargeWidth, kLargeHeight);
                const Map<String, String> on = Tree();
                const auto onLine = on.find(control.name);
                ASSERT_NE(onLine, on.end());
                EXPECT_EQ(onLine->second, TreeLine("UIElement", control, true)) << label << " " << control.name << " in ui_tree with the variable on";
                const String flipped = control.disabled || action.empty() ? String() : Format("{}={}", action, control.off);
                EXPECT_EQ(emitted(ClickOn(*canvas, *element)), flipped) << label << " a click on " << control.name << " with the variable on";
                CoreManager::GetUIVars().Clear();
                Draw(kLargeWidth, kLargeHeight);
            }
        }

        /// Every control that is not a member of a group is disabled by its group (the way a `UISegmented` or a form disables what it holds): a click on it, or on a part of it,
        /// emits nothing. A member of a group takes its flags from the group at every draw, so it is not set by hand
        void CheckGroupDisabled(const String& label, const Expectation& expectation) {
            Set<const UIElement*> members;
            Vector<UIElement*> clickers;
            for (const CanvasRef& ref : _canvases) {
                WalkElements(ref.canvas->GetRoot(), [&](UIElement& element) {
                    if (element.Cast<UISegmented>() != nullptr) {
                        WalkElements(element, [&](UIElement& member) { members.insert(&member); });
                    }
                    if (element.GetComponent<UIInputClicker>() != nullptr) {
                        clickers.push_back(&element);
                    }
                });
            }
            for (UIElement* element : clickers) {
                element->groupDisabled = !members.contains(element);
            }
            Draw(kLargeWidth, kLargeHeight);
            for (const Control& control : expectation.controls) {
                const UICanvasComponent* canvas = nullptr;
                const UIElement* element = Find(control.name, &canvas);
                if (element != nullptr && element->groupDisabled) {
                    EXPECT_TRUE(ClickOn(*canvas, *element).empty()) << label << " " << control.name << " answers a click while its group disables it";
                }
            }
            for (UIElement* element : clickers) {
                element->groupDisabled = false;
            }
            Draw(kLargeWidth, kLargeHeight);
        }

        Scene* _scene = nullptr;
        Vector<CanvasRef> _canvases;
    };

    TEST(ContentMigrationAfterFixturesTest, EveryFixtureIsLoadedOrSkippedWithAReason) {
        Set<String> found;
        for (const char* folder : {"ui_button", "ui_group", "ui_value", "ui_text"}) {
            ASSERT_TRUE(IsFolder(FixtureFolder(folder))) << FixtureFolder(folder).CStr();
            for (const String& name : CaseNames(FixtureFolder(folder))) {
                found.insert(Key(folder, name.c_str()));
            }
        }
        Set<String> known;
        for (const Expectation& expectation : Expectations()) {
            known.insert(Key(expectation.folder, expectation.name));
        }
        for (const char* skipped : kSkipped) {
            EXPECT_TRUE(known.insert(skipped).second) << skipped << " is both loaded and skipped";
        }
        EXPECT_EQ(found, known) << "a fixture pair with no entry in Expectations() or kSkipped, or an entry with no pair";
    }

    TEST(ContentMigrationAfterFixturesTest, ASkippedFixtureHoldsATypeALaterStepRewrites) {
        static const std::regex removed(R"re(type="(UIButton|UILabel|UIImage|UIToggle|UISlider|UIDropdown)")re");
        static const std::regex removedInText(R"re(type="(UIButton|UILabel|UIImage|UIToggle|UISlider)")re");
        for (const char* skipped : kSkipped) {
            const String key = skipped;
            const String folder = key.substr(0, key.find('/'));
            const String name = key.substr(key.find('/') + 1);
            const String xml = ReadFile(FixtureFolder(folder.c_str()) / Format("{}.after.xml", name));
            ASSERT_FALSE(xml.empty()) << key;
            EXPECT_TRUE(std::regex_search(xml.c_str(), removed)) << key << " holds no such element: load it instead of skipping it";
        }
        for (const Expectation& expectation : Expectations()) {
            const String xml = ReadFile(FixtureFolder(expectation.folder) / Format("{}.after.xml", expectation.name));
            ASSERT_FALSE(xml.empty()) << expectation.name;
            // The dropdown stays a class: in `ui_text/` it is the final form, with its header as a text component
            const bool isText = String(expectation.folder) == "ui_text";
            EXPECT_FALSE(std::regex_search(xml.c_str(), isText ? removedInText : removed)) << Key(expectation.folder, expectation.name) << " holds an element of a class that is removed: skip it";
        }
    }

    /// The parameter is the index of the case in Expectations()
    class ContentMigrationAfterTest : public ContentMigrationAfterFixture, public ::testing::WithParamInterface<size_t> {};

    TEST_P(ContentMigrationAfterTest, TheComposedScreenBehaves) {
        const Expectation& expectation = Expectations()[GetParam()];
        const String label = Key(expectation.folder, expectation.name);
        const String xml = SceneManagerXml(ReadFile(FixtureFolder(expectation.folder) / Format("{}.after.xml", expectation.name)));
        ASSERT_FALSE(xml.empty());
        LoadCase(xml);
        ASSERT_NE(_scene, nullptr);

        for (const String& finding : ValidatorFindings()) {
            EXPECT_TRUE(kExpectedIssues.contains(Format("{} | {}", label, finding))) << label << ": the validator finds on the size matrix: " << finding;
        }

        // The controls have a rect at the second output size too
        Draw(kSmallWidth, kSmallHeight);
        for (const Control& control : expectation.controls) {
            const UIElement* element = Find(control.name);
            ASSERT_NE(element, nullptr) << label << ": no element " << control.name;
            EXPECT_FALSE(element->rect.IsEmpty()) << label << " " << control.name << " has no rect at " << kSmallWidth << " x " << kSmallHeight;
        }
        Draw(kLargeWidth, kLargeHeight);

        const Map<String, String> tree = Tree();
        for (const Control& control : expectation.controls) {
            CheckControl(label, control, tree);
        }
        CheckGroupDisabled(label, expectation);
    }

    /// The pictures of a claim button (`ui_text/picture_under_clicker`): a picture component follows the state of the clicker above it, and the step writes its three state tints equal
    /// to its tint so that it keeps the colour the `UIImage` had; the tints of every picture drawn are the same at rest, under the pointer, pressed and disabled
    class ContentMigrationPictureTest : public ContentMigrationAfterFixture {
    protected:
        /// The tints of the pictures drawn in the last frame (the test gives every sprite the same texture), in draw order
        Vector<uint32_t> PictureTints() const {
            Vector<uint32_t> tints;
            for (const DrawCall& call : _renderer->calls) {
                if (call.kind == DrawKind::Texture && call.texture == _icon.Get()) {
                    tints.push_back((static_cast<uint32_t>(call.color.r) << 24) | (static_cast<uint32_t>(call.color.g) << 16) | (static_cast<uint32_t>(call.color.b) << 8) | call.color.a);
                }
            }
            return tints;
        }
    };

    TEST_F(ContentMigrationPictureTest, APictureUnderAClickerKeepsItsColourInEveryState) {
        LoadCase(SceneManagerXml(ReadFile(FixtureFolder("ui_text") / "picture_under_clicker.after.xml")));
        ASSERT_NE(_scene, nullptr);
        Draw(kLargeWidth, kLargeHeight);
        const Vector<uint32_t> atRest = PictureTints();
        ASSERT_EQ(atRest.size(), 4u) << "three tiles on two buttons and one picture beside them";

        for (const char* name : {"Pung", "Chow0"}) {
            const UICanvasComponent* canvas = nullptr;
            UIElement* button = Find(name, &canvas);
            ASSERT_NE(button, nullptr) << name;
            const Vec2 centre = OutputCenter(*canvas, *button);

            CoreManager::GetUIInput().DispatchMouseMotion(Motion(centre.x, centre.y));
            Draw(kLargeWidth, kLargeHeight);
            EXPECT_TRUE(button->hovered) << name;
            EXPECT_EQ(PictureTints(), atRest) << name << " hovered";

            CoreManager::GetUIInput().DispatchMouseButtonDown(Button(centre.x, centre.y, true));
            Draw(kLargeWidth, kLargeHeight);
            EXPECT_TRUE(button->pressed) << name;
            EXPECT_EQ(PictureTints(), atRest) << name << " pressed";
            CoreManager::GetUIInput().DispatchMouseButtonUp(Button(centre.x, centre.y, false));
            Park();

            UIInputClicker* clicker = button->GetComponent<UIInputClicker>();
            ASSERT_NE(clicker, nullptr) << name;
            clicker->disabled = true;
            Draw(kLargeWidth, kLargeHeight);
            EXPECT_EQ(PictureTints(), atRest) << name << " disabled";
            clicker->disabled = false;
            Draw(kLargeWidth, kLargeHeight);
        }
    }

    class ContentMigrationEnabledTest : public Fixture {};

    /// Step 5 (`component_enabled/`): before it a scene component ran whatever its `enabled` said, so every component of a migrated file is awake, inline, nested, from a node
    /// file and under the override of a reference
    TEST_F(ContentMigrationEnabledTest, EveryMigratedSceneComponentRunsAsBefore) {
        const Path folder = FixtureFolder("component_enabled");
        const XmlConfig config = XmlConfig::Create();
        ASSERT_TRUE(config.LoadFromString(ReadFile(folder / "scene_config.after.xml")));
        const NodeFileLoader loader = [&folder](StringView, pugi::xml_document& out, String&) { return static_cast<bool>(out.load_string(ReadFile(folder / "node_file.after.xml").c_str())); };
        SceneLoadFindings findings;
        _manager = LoadSceneManager(config.GetRoot(), loader, "component_enabled", &findings);
        EXPECT_TRUE(findings.expansionErrors.empty());
        EXPECT_TRUE(findings.errors.empty());
        _manager->Initialize();
        Scene* scene = _manager->GetSceneByName("Main"_intern);
        ASSERT_NE(scene, nullptr);

        // Box 5, its child 1, the node file with its override 4 and its child 1, the canvas 1
        EXPECT_EQ(CountAwakeComponents(scene->GetRootNode()), 12u);
    }

    class ContentMigrationOverridesTest : public Fixture {};

    /// Step 7 (`node_override_patches/`): it leaves the overrides alone, so the override forms from before the patch elements load with nothing to report and mean what they did: a field
    /// an override gives replaces the file's field whole, a list too
    TEST_F(ContentMigrationOverridesTest, AnOverrideFromBeforeThePatchElementsStillReplacesItsFieldWhole) {
        const Path folder = FixtureFolder("node_override_patches");
        const XmlConfig config = XmlConfig::Create();
        ASSERT_TRUE(config.LoadFromString(ReadFile(folder / "scene_config.after.xml")));
        const NodeFileLoader loader = [&folder](StringView, pugi::xml_document& out, String&) { return static_cast<bool>(out.load_string(ReadFile(folder / "node_file.after.xml").c_str())); };
        SceneLoadFindings findings;
        _manager = LoadSceneManager(config.GetRoot(), loader, "node_override_patches", &findings);
        EXPECT_TRUE(findings.expansionErrors.empty());
        EXPECT_TRUE(findings.expansionWarnings.empty());
        EXPECT_TRUE(findings.errors.empty());
        EXPECT_TRUE(findings.warnings.empty());
        _manager->Initialize();
        Scene* scene = _manager->GetSceneByName("Main"_intern);
        ASSERT_NE(scene, nullptr);

        const auto canvasOf = [scene](StringView name) -> const UICanvasComponent& {
            const SceneNode* node = FindNodeBelow<const SceneNode>(scene->GetRootNode(), name);
            return Require(Require(node).GetComponent<UICanvasComponent>());
        };
        const auto namesOf = [](const Vector<IntrusivePtr<UIElement>>& elements) {
            Vector<String> names;
            for (const auto& element : elements) {
                names.push_back(element->name.CStr());
            }
            return names;
        };

        EXPECT_EQ(namesOf(canvasOf("Plain")._elements), (Vector<String>{"Plate", "Title"}));
        EXPECT_EQ(namesOf(Require(At(canvasOf("Plain")._elements, 0)).children), (Vector<String>{"Seat"}));
        EXPECT_FALSE(canvasOf("Plain")._visible);
        EXPECT_EQ(namesOf(canvasOf("Retitled")._elements), (Vector<String>{"Heading"}));
        EXPECT_TRUE(canvasOf("Retitled")._visible);
        EXPECT_TRUE(canvasOf("Emptied")._elements.empty());

        const SceneNode& moved = Require(FindNodeBelow<const SceneNode>(scene->GetRootNode(), "Moved"));
        const NodeBoxValues box = ReadNodeBox(Require(moved.FindTransform()), moved.FindRect());
        EXPECT_EQ(box.rect.x, 100.0f);
        EXPECT_EQ(box.rect.y, 20.0f);
        const Color color = Require(moved.GetComponent<QuadRendererComponent>())._color;
        EXPECT_EQ((Vector<int>{color.r, color.g, color.b, color.a}), (Vector<int>{200, 110, 40, 255}));
        EXPECT_EQ(moved.GetChildren().size(), 1u);
    }

    class ContentMigrationBoxTest : public Fixture {
    protected:
        /// "path: x y width height, rotation, pivot" of every node of the scene of the migrated fixture @p name, in tree order; a reference reads the `after` file of the same
        /// folder that it names
        Vector<String> MigratedBoxes(const char* name) {
            Vector<String> lines;
            if (Scene* scene = LoadMigratedScene(name)) {
                DescribeBoxes(scene->GetRootNode(), "", lines);
            }
            return lines;
        }

        Scene* LoadMigratedScene(const char* name, const char* fixtures = "transform_3d") {
            const Path folder = FixtureFolder(fixtures);
            const XmlConfig config = XmlConfig::Create();
            EXPECT_TRUE(config.LoadFromString(SceneManagerXml(ReadFile(folder / Format("{}.after.xml", name)))));
            const NodeFileLoader loader = [&folder](StringView ref, pugi::xml_document& out, String&) {
                return static_cast<bool>(out.load_string(ReadFile(folder / Format("{}.after.xml", PathStem(ref))).c_str()));
            };
            SceneLoadFindings findings;
            _manager = LoadSceneManager(config.GetRoot(), loader, name, &findings);
            EXPECT_TRUE(findings.expansionErrors.empty());
            EXPECT_TRUE(findings.errors.empty());
            _manager->Initialize();
            return _manager->GetSceneByName("Main"_intern);
        }

        /// A box a `before` file wrote, in the numbers of the scene
        struct WrittenBox {
            const char* path;
            Rect rect;
            float rotation = 0.0f;
        };

        /// The boxes of the migrated fixture @p name stand where @p written has them, up to what composing them from relative numbers costs
        void ExpectBoxes(const char* name, const Vector<WrittenBox>& written, const char* fixtures = "transform_3d") {
            constexpr float kComposed = 1e-3f;
            Scene* const scene = LoadMigratedScene(name, fixtures);
            ASSERT_NE(scene, nullptr);
            for (const WrittenBox& expected : written) {
                const SceneNode* node = &scene->GetRootNode();
                for (StringView rest = expected.path; node != nullptr && !rest.empty();) {
                    const size_t slash = rest.find('/');
                    node = FindNodeBelow(*node, rest.substr(0, slash));
                    rest = slash == StringView::npos ? StringView{} : rest.substr(slash + 1);
                }
                ASSERT_NE(node, nullptr) << expected.path;
                const TransformComponent* const transform = node->FindTransform();
                ASSERT_NE(transform, nullptr) << expected.path;
                const NodeBoxValues box = ReadNodeBox(*transform, node->FindRect());
                EXPECT_NEAR(box.rect.x, expected.rect.x, kComposed) << expected.path;
                EXPECT_NEAR(box.rect.y, expected.rect.y, kComposed) << expected.path;
                EXPECT_EQ(box.rect.w, expected.rect.w) << expected.path;
                EXPECT_EQ(box.rect.h, expected.rect.h) << expected.path;
                EXPECT_NEAR(box.rotationDegrees, expected.rotation, kComposed) << expected.path;
            }
        }

    private:
        static void DescribeBoxes(const SceneNode& parent, const String& prefix, Vector<String>& lines) {
            for (const auto& node : parent.GetChildren()) {
                const String path = Format("{}{}", prefix, node->GetName().CStr());
                if (const TransformComponent* transform = node->FindTransform()) {
                    const NodeBoxValues box = ReadNodeBox(*transform, node->FindRect());
                    lines.push_back(Format("{}: {} {} {} {}, {}, {} {}", path, box.rect.x, box.rect.y, box.rect.w, box.rect.h, box.rotationDegrees, box.pivot.x, box.pivot.y));
                } else {
                    lines.push_back(Format("{}: no box", path));
                }
                DescribeBoxes(*node, Format("{}/", path), lines);
            }
        }
    };

    /// Step 6 (`transform_3d/`): the expected boxes are those the engine of version 6 gave the `before` files, where a RectComponent of a node held its box and a transform held
    /// it for a node without one, 1 by 1 about its centre unless it said otherwise, and every position was one of the scene. An instance an override moves is the exception:
    /// the nodes nested in its file follow it now
    TEST_F(ContentMigrationBoxTest, EveryNodeOfAMigratedSceneKeepsItsBox) {
        EXPECT_EQ(MigratedBoxes("scene_config"), (Vector<String>{"Box: 10 20 64 32, 90, 0 1", "Spread: 100 50 40 1, 0, 0.5 0.25", "Spread/Leaf: 3 4 1 8, 0, 0.5 0.5", "Spread/Unplaced: no box",
                                                                 "Inline: 0 0 5 6, 0, 0.5 0.5", "Hud: no box"}));
    }

    TEST_F(ContentMigrationBoxTest, EveryMigratedInstanceOfANodeFileKeepsItsBox) {
        EXPECT_EQ(MigratedBoxes("override"),
                  (Vector<String>{"Moved: 200 100 48 24, 0, 0 1", "Moved/Spark: 210 90 4 4, 0, 0.5 0.5", "Resized: 100 100 10 12, 0, 0.5 1", "Resized/Spark: 110 90 4 4, 0, 0.5 0.5",
                                  "Shifted: 100 300 32 24, 0, 0.5 1", "Shifted/Spark: 110 290 4 4, 0, 0.5 0.5", "Kept: 9 8 50 70, 0, 0.5 0.5", "Kept/RectFirst: 14 0 11 1, 0, 0.5 0",
                                  "Untouched: 7 8 50 60, 0, 0 0.5", "Untouched/RectFirst: 12 0 11 1, 0, 0.5 0", "Plain: 100 100 32 24, 0, 0.5 1", "Plain/Spark: 110 90 4 4, 0, 0.5 0.5"}));
    }

    TEST_F(ContentMigrationBoxTest, NestedNodesMeasuredFromTheNodeAboveStandWhereTheSceneHadThem) {
        ExpectBoxes("nested", {{"Board", {100.2f, 50.0f, 400.0f, 300.0f}},
                               {"Board/Tile", {167.5f, 20.0f, 32.0f, 32.0f}},
                               {"Board/Tile/Mark", {170.0f, 20.0f, 4.0f, 4.0f}, 45.0f},
                               {"Board/Group/Under", {0.0f, 50.1f, 8.0f, 8.0f}},
                               {"Column", {0.0f, 200.0f, 1.0f, 1.0f}},
                               {"Column/Cell", {12.0f, 200.0f, 1.0f, 1.0f}}});
    }

    TEST_F(ContentMigrationBoxTest, NodesUnderATurnedNodeStandAndTurnAsTheSceneHadThem) {
        ExpectBoxes("turned_ancestor", {{"Wheel", {100.0f, 100.0f, 80.0f, 40.0f}, 90.0f},
                                        {"Wheel/Spoke", {130.0f, 60.0f, 20.0f, 10.0f}, 90.0f},
                                        {"Wheel/Spoke/Tip", {200.0f, 210.0f, 6.0f, 6.0f}},
                                        {"Wheel/Group/Level", {100.0f, 100.0f, 80.0f, 40.0f}},
                                        {"Tilted", {400.0f, 300.0f, 100.0f, 50.0f}, 30.0f},
                                        {"Tilted/Chip", {420.0f, 340.0f, 8.0f, 8.0f}, -15.5f}});
    }

    /// Step 7 (`node_override_patches/`): a node of `<children>` that had a `ref` up to version 7 is still the inline node written, while one of `<nodes>` is still an instance
    TEST_F(ContentMigrationBoxTest, ANodeInsideChildrenThatHadARefIsStillTheInlineNodeWritten) {
        ExpectBoxes("nested_ref",
                    {{"Parent", {100.0f, 50.0f, 1.0f, 1.0f}},
                     {"Parent/Placed", {120.0f, 60.0f, 1.0f, 1.0f}},
                     {"Parent/Sized", {30.0f, 0.0f, 48.0f, 1.0f}},
                     {"Parent/Sized/Leaf", {130.0f, 70.0f, 1.0f, 1.0f}},
                     {"Parent/Sized/Leaf/Deep", {131.0f, 72.0f, 1.0f, 1.0f}},
                     {"Wheel/Level", {100.0f, 100.0f, 80.0f, 40.0f}},
                     {"Instance", {10.0f, 20.0f, 12.0f, 32.0f}}},
                    "node_override_patches");

        ASSERT_NE(_manager, nullptr);
        Scene* const scene = _manager->GetSceneByName("Main"_intern);
        ASSERT_NE(scene, nullptr);
        // The node file the node named has a child and components of its own: none of it is read
        const SceneNode* const bare = FindNodeBelow(scene->GetRootNode(), "Bare");
        ASSERT_NE(bare, nullptr);
        EXPECT_TRUE(bare->GetComponents().empty());
        EXPECT_TRUE(bare->GetChildren().empty());
    }

    TEST_F(ContentMigrationBoxTest, ATurnWrittenInDegreesComesOutTheSameAsAQuaternion) {
        ExpectBoxes("rotation", {{"Level", {10.0f, 20.0f, 1.0f, 1.0f}},
                                 {"Back", {30.0f, 0.0f, 20.0f, 10.0f}, -90.0f},
                                 {"Round", {0.0f, 0.0f, 1.0f, 1.0f}},
                                 {"Half", {0.0f, 0.0f, 1.0f, 1.0f}, 180.0f},
                                 {"Spread", {100.0f, 0.0f, 40.0f, 1.0f}, 30.5f},
                                 {"Straightened", {100.0f, 100.0f, 32.0f, 24.0f}},
                                 {"Tipped", {5.0f, 100.0f, 32.0f, 9.0f}, 15.0f}});
    }

    TEST_F(ContentMigrationBoxTest, ANodeWhoseTransformSaidNothingOfItsBoxKeepsTheBoxOfOneByOne) {
        EXPECT_EQ(MigratedBoxes("nothing_to_move"), (Vector<String>{"Marker: 0 0 1 1, 0, 0.5 0.5", "Marker/Placed: 5 6 1 1, 45, 0.5 0.5", "Marker/Boxed: 1 0 2 3, 0, 0.5 0.5"}));
    }

    INSTANTIATE_TEST_SUITE_P(Fixtures, ContentMigrationAfterTest, ::testing::Range<size_t>(0, Expectations().size()), [](const ::testing::TestParamInfo<size_t>& info) {
        const Expectation& expectation = Expectations()[info.param];
        return std::string(expectation.folder) + "_" + expectation.name;  //-NoStd: gtest takes the test name from a std::string
    });

}  // namespace BECore::Tests
