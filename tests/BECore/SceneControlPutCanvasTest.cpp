// The control method `scene_put` for the element tree of a canvas: the elements and UI components a put inserts, removes and replaces.

#include <BECore/SceneControlPutFixture.h>
#include <BECore/SceneControlPutTest.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UITextComponent.h>
#include <Common/FreshText.h>
#include <Common/TestText.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr const char* kSceneConfig = R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>
  <node name="Hud"><components>
    <component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize">
      <elements>
        <element type="UIElement" name="Title" x="8" y="8" width="184" height="30" color="@primary" cornerRadius="6">
          <components><component type="UITextComponent" text="Title" textColor="@accent" /></components>
          <children><element type="UIElement" name="Mark" width="4" height="4" /><element type="UIElement" name="Dot" width="2" height="2" /></children>
        </element>
        <element type="UIElement" name="Middle" width="10" height="10" />
        <element type="UIElement" name="Last" width="20" height="20">
          <children><element type="UIElement" name="Leaf" width="1" height="1" /></children>
        </element>
      </elements>
    </component>
  </components></node>
  <node name="Shapes"><components>
    <component type="PutShapesComponent" />
  </components></node>
</nodes></scene></scenes></SceneManager>
)";

        constexpr StringView kClicker = R"({"type":"UIInputClicker"})";

        String NewElement(StringView name) {
            return Format(R"({{"name":"{}","type":"UIElement"}})", name);
        }

        /// @p entry with its list @p key holding @p list
        String WithList(StringView entry, StringView key, StringView list) {
            const JsonDoc doc{entry};
            return With(entry, Format(R"("{}":{})", key, RawOf(doc.Root(), key)), Format(R"("{}":{})", key, list));
        }

        /// The names of @p elements, joined by spaces
        String NamesOf(const Vector<IntrusivePtr<UIElement>>& elements) {
            String names;
            for (const auto& element : elements) {
                if (!names.empty()) {
                    names.append(" ");
                }
                names.append(element->name.ToStringView().data(), element->name.ToStringView().size());
            }
            return names;
        }

        class SceneControlPutCanvasTest : public ScenePutFixture {
        protected:
            void SetUp() override {
                LoadScene(kSceneConfig);
                _canvas = ComponentsOf("Hud")[0];
                _elements = EntriesIn(_canvas, "elements");
            }

            UICanvasComponent& Canvas() {
                return Require(Node("Hud").GetComponent<UICanvasComponent>());
            }

            UIElement& Element(PoolString name) {
                return Require(Canvas().GetRoot().FindByName(name));
            }

            /// The entry of the node `Hud` whose canvas has these elements
            String HudWith(StringView elements) const {
                return Format(R"({{"components":[{}]}})", WithList(_canvas, "elements", elements));
            }

            String _canvas;            // the canvas entry as the scene was loaded
            Vector<String> _elements;  // the entries of its elements: Title, Middle, Last
        };

    }  // namespace

    TEST_F(SceneControlPutCanvasTest, ListsBelowAnElementChangeBesideWritesInTheListItStandsIn) {
        const UIElement* const title = &Element("Title"_intern);
        const UIElement* const mark = &Element("Mark"_intern);
        // Held, so that no new element gets its address
        const IntrusivePtr<UIElement> dot(&Element("Dot"_intern));
        const UIElement* const middle = &Element("Middle"_intern);
        const UIElement* const last = &Element("Last"_intern);
        const UIComponent* const text = title->components[0].Get();
        const Vector<String> children = EntriesIn(_elements[0], "children");
        const Vector<String> parts = EntriesIn(_elements[0], "components");
        const Vector<String> leaves = EntriesIn(_elements[2], "children");
        String heading = WithList(_elements[0], "children", ListOf(children[0], NewElement("Between"), With(children[1], R"("width":"2")", R"("width":"3")")));
        heading = WithList(heading, "components", ListOf(parts[0], kClicker));
        heading = With(heading, R"("name":"Title")", R"("name":"Heading")");
        const String end = With(WithList(_elements[2], "children", ListOf(leaves[0], NewElement("Bud"))), R"("name":"Last")", R"("name":"End")");

        PutStructure("Hud", HudWith(ListOf(heading, _elements[1], end)));

        EXPECT_EQ(&Element("Heading"_intern), title);
        EXPECT_EQ(&Element("End"_intern), last);
        EXPECT_EQ(&Element("Middle"_intern), middle);
        EXPECT_EQ(&Element("Mark"_intern), mark);
        EXPECT_EQ(NamesOf(title->children), "Mark Between Dot");
        // The same length would keep the objects: here Dot is the changed end of a longer list
        EXPECT_NE(&Element("Dot"_intern), dot.Get());
        ASSERT_EQ(title->components.size(), 2u);
        EXPECT_EQ(title->components[0].Get(), text);
        EXPECT_EQ(title->components[1]->GetTypeMeta().typeName, "UIInputClicker");
        EXPECT_EQ(NamesOf(last->children), "Leaf Bud");
        EXPECT_TRUE(IsTouched(Node("Hud").GetRuntimeId(), "UICanvasComponent"));
    }

    TEST_F(SceneControlPutCanvasTest, TheEqualEndsOfAChangedListStayAndTheRestIsMadeAnew) {
        // Held, so that no new element gets its address
        const IntrusivePtr<UIElement> title(&Element("Title"_intern));
        const UIElement* const last = &Element("Last"_intern);

        PutStructure("Hud", HudWith(ListOf(_elements[0], NewElement("One"), NewElement("Two"), _elements[2])));

        EXPECT_EQ(NamesOf(Canvas().GetRoot().children), "Title One Two Last");
        EXPECT_EQ(&Element("Title"_intern), title.Get());
        EXPECT_EQ(&Element("Last"_intern), last);
        EXPECT_EQ(Canvas().GetRoot().FindByName("Middle"_intern), nullptr);

        const Vector<String> now = EntriesIn(ComponentsOf("Hud")[0], "elements");
        PutStructure("Hud", HudWith(ListOf(With(now[0], R"("width":"184")", R"("width":"100")"), now[3])));

        EXPECT_EQ(NamesOf(Canvas().GetRoot().children), "Title Last");
        EXPECT_NE(&Element("Title"_intern), title.Get());
        EXPECT_EQ(&Element("Last"_intern), last);
        PutStructure("Hud", HudWith("[]"));
        EXPECT_TRUE(Canvas().GetRoot().children.empty());
    }

    TEST_F(SceneControlPutCanvasTest, UIComponentsOfAnotherOrderAreMadeAnew) {
        const String part = EntriesIn(_elements[0], "components")[0];
        const auto titleWith = [&](StringView parts) { return HudWith(ListOf(WithList(_elements[0], "components", parts), _elements[1], _elements[2])); };
        const UIElement& title = Element("Title"_intern);
        const auto types = [&title] { return Format("{} {}", title.components.front()->GetTypeMeta().typeName, title.components.back()->GetTypeMeta().typeName); };

        PutStructure("Hud", titleWith(ListOf(kClicker, With(part, R"("text":"Title")", R"("text":"Dot")"))));

        EXPECT_EQ(types(), "UIInputClicker UITextComponent");
        const Vector<String> now = EntriesIn(EntriesIn(ComponentsOf("Hud")[0], "elements")[0], "components");

        PutStructure("Hud", titleWith(ListOf(now[1], now[0])));

        EXPECT_EQ(types(), "UITextComponent UIInputClicker");
        EXPECT_EQ(Require(title.components.front()->Cast<UITextComponent>()).text, "Dot");
    }

    TEST_F(SceneControlPutCanvasTest, AValueNoReaderTakesStaysInAnElementThatMovesInItsList) {
        // Saved as null
        Element("Dot"_intern).style.fontSize = std::numeric_limits<float>::quiet_NaN();
        Element("Last"_intern).style.fontSize = std::numeric_limits<float>::quiet_NaN();
        const UIElement* const last = &Element("Last"_intern);
        const Vector<String> now = EntriesIn(ComponentsOf("Hud")[0], "elements");

        PutStructure("Hud", HudWith(ListOf(now[0], now[2])));

        EXPECT_EQ(&Element("Last"_intern), last);
        EXPECT_TRUE(std::isnan(last->style.fontSize));
        const Vector<String> then = EntriesIn(ComponentsOf("Hud")[0], "elements");
        const Vector<String> children = EntriesIn(then[0], "children");
        const UIElement* const dot = &Element("Dot"_intern);

        PutStructure("Hud", HudWith(ListOf(WithList(then[0], "children", ListOf(children[0], NewElement("Between"), children[1])), then[1])));

        EXPECT_EQ(&Element("Dot"_intern), dot);
        EXPECT_TRUE(std::isnan(dot->style.fontSize));
        // A copy is a new element, and a new one takes no such value
        const Vector<String> moved = EntriesIn(ComponentsOf("Hud")[0], "elements");
        ExpectRefused("Hud", HudWith(ListOf(moved[0], moved[1], moved[1])), "bad_snapshot", "elements[2].fontSize");
    }

    TEST_F(SceneControlPutCanvasTest, TheBadFieldsOfSeveralElementsAreNamedTogetherAndAColourWithItsTextForm) {
        const StringView coloured = R"({"name":"Bad","components":[{"type":"UITextComponent","textColor":{"r":1}}]})";

        const ControlReply reply = Put("Hud", HudWith(ListOf(_elements[0], _elements[1], _elements[2], coloured, R"({"name":"Worse","fontSize":null})")));

        EXPECT_EQ(reply.ErrorCode(), "bad_snapshot");
        for (const StringView fault : {R"(textColor: wants a colour text "r,g,b,a"; got an object)", "elements[4].fontSize: wants a number; got null"}) {
            EXPECT_TRUE(Contains(reply.ErrorMessage(), fault)) << reply.ErrorMessage().c_str();
        }
    }

    TEST_F(SceneControlPutCanvasTest, ARefusedElementChangesNothingAndInternsNothing) {
        const String fresh = FreshText("putElementRefused");
        const String good = NewElement(Format("{}_good", StringView(fresh)));
        // A rename and a new element that would pass come with each
        const auto refuse = [&](StringView element, StringView code, StringView place) {
            ExpectRefused("Hud", With(HudWith(ListOf(_elements[0], _elements[1], _elements[2], good, element)), R"({"components")", Format(R"({{"name":"{}","components")", StringView(fresh))), code,
                          place);
        };

        refuse(R"({"name":"Bad","type":"NoSuchElement"})", "bad_snapshot", "elements[4]");
        refuse(R"({"name":"Bad","nmae":1})", "bad_snapshot", "elements[4].nmae");
        refuse(R"({"name":"Bad","width":"wide"})", "bad_snapshot", "elements[4]");
        refuse(R"({"name":"Bad","fontSize":null})", "bad_snapshot", "elements[4].fontSize");
        refuse("7", "bad_snapshot", "elements[4]");
        refuse("null", "bad_snapshot", "elements[4]");
        refuse(R"({"name":"Bad","enabled":false})", "bad_snapshot", "elements[4].enabled");
        refuse(R"({"name":"Bad","children":[{"name":"Worse","nmae":1}]})", "bad_snapshot", "elements[4].children[0].nmae");
        refuse(R"({"name":"Bad","components":[{}]})", "bad_snapshot", "elements[4].components[0]");
        refuse(R"({"name":"Bad","components":[{"type":"NoSuchPart"}]})", "bad_snapshot", "elements[4]");
        refuse(R"({"name":"Bad","components":[{"type":"UITextComponent"},{"type":"UITextComponent"}]})", "component_exists", "elements[4].components[1]");
        refuse(R"({"name":"Bad","components":[{"type":"UITextComponent","text":"a\u0000b"}]})", "bad_snapshot", "elements[4]");

        const String part = EntriesIn(_elements[0], "components")[0];
        const auto refusePart = [&](StringView parts, StringView code, StringView place) {
            ExpectRefused("Hud", HudWith(ListOf(WithList(_elements[0], "components", parts), _elements[1])), code, place);
        };
        refusePart(ListOf(part, part), "component_exists", "elements[0].components[1]");
        refusePart(ListOf(part, R"({"type":"NoSuchPart"})"), "bad_snapshot", "elements[0].components[1]");

        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());
        EXPECT_FALSE(PoolString::Find(StringView(Format("{}_good", StringView(fresh)))).has_value());
    }

    TEST_F(SceneControlPutCanvasTest, OutsideTheAuthoringModeANewElementTakesOnlyNamesTheProgramKnows) {
        _authoring = false;
        const String fresh = FreshText("putElementUnknown");

        ExpectRefused("Hud", HudWith(ListOf(_elements[0], _elements[1], _elements[2], NewElement(fresh))), "interning", "elements[3]");
        EXPECT_FALSE(PoolString::Find(StringView(fresh)).has_value());

        PutStructure("Hud", HudWith(ListOf(_elements[0], _elements[1], _elements[2], NewElement("Mark"))));
    }

    TEST_F(SceneControlPutCanvasTest, AChangedTreeSurvivesASaveAndAReload) {
        const Vector<String> box = ComponentsOf("Shapes");
        const String hud = Format(R"({{"children":[],"components":[{}],"layer":2,"name":"Made"}})", box[0]);
        const String heading = WithList(_elements[0], "children", ListOf(NewElement("First")));
        const String canvas = WithList(_canvas, "elements", ListOf(heading, _elements[2], NewElement("Tail")));
        const String root = Snapshot();
        const String node = With(Snapshot("Hud"), _canvas, canvas);
        ASSERT_TRUE(Put("", With(root, ListOf(Snapshot("Hud"), Snapshot("Shapes")), ListOf(hud, node))).IsOk());
        const String put = Snapshot();

        const ControlReply saved = Call("scene_save", "{}");
        ASSERT_TRUE(saved.IsOk()) << saved.ErrorMessage().c_str();
        const IntrusivePtr<SceneManager> reloaded = Load();
        _active = reloaded->GetSceneByName("Main"_intern);

        EXPECT_EQ(WithoutIds(Snapshot()), WithoutIds(put));
        _active = _scene;
    }

    TEST_F(SceneControlPutCanvasTest, TheEntriesOfAMapAndTheAlternativeOfAVariantAreFieldWrites) {
        const PutShapesComponent& shapes = Require(Node("Shapes").GetComponent<PutShapesComponent>());
        String filled = With(ComponentsOf("Shapes")[0], R"("table":[])", R"("table":[{"key":"a","value":1},{"key":"b","value":2}])");
        filled = With(filled, R"("shape":{"index":0,"value":{"x":0.0,"y":0.0}})", R"("maybe":5,"shape":{"index":1,"value":[7,8]})");

        PutStructure("Shapes", Format(R"({{"components":[{}]}})", filled));

        EXPECT_EQ(&Require(Node("Shapes").GetComponent<PutShapesComponent>()), &shapes);
        EXPECT_EQ(shapes.table.size(), 2u);
        EXPECT_EQ(shapes.maybe, Optional<int32_t>(5));
        EXPECT_EQ(shapes.shape.index(), 1u);

        PutStructure("Shapes", Format(R"({{"components":[{}]}})", With(With(ComponentsOf("Shapes")[0], R"(,{"key":"b","value":2})", ""), R"("maybe":5,)", "")));

        EXPECT_EQ(shapes.table.size(), 1u);
        EXPECT_FALSE(shapes.maybe.has_value());
    }

}  // namespace BECore::Tests
