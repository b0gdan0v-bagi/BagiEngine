// What a scene save does to the elements of a canvas in the file: the ones the change did not touch stay as written, and a new one holds no defaults.

#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneElementPatch.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIInputClicker.h>
#include <BECore/UI/UITextComponent.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // The parts of a hand-written canvas: a sparse element, one with spellings of its own and comments inside and above, one that is switched off
        constexpr const char* kTitle = R"(
          <!-- the title -->
          <element type="UIElement" name="Title" anchor="TopLeft" x="240" y="24" width="800" height="72" fontSize="52">
            <components>
              <component type="UITextComponent" text="Echo Bells" textColor="255,214,140,255" align="Center" verticalAlign="Center" wrap="false"/>
            </components>
          </element>)";
        constexpr const char* kBell = R"(
          <element name="Bell" type="UIElement" anchor="TopLeft" x="190.0" y="190" width="180" height="230" color="122,50,56,255" cornerRadius="90,90,24,24">
            <components>
              <!-- rings on a click -->
              <component type="UIInputClicker" action="BellRing" value="1"/>
            </components>
            <children>
              <element type="UIElement" name="Light" anchor="Stretch" visible="false"/>
            </children>
          </element>)";
        constexpr const char* kOff = R"(<element type="UIElement" name="Off" enabled="false" x="9"/>)";
        constexpr const char* kStart = R"(<element type="UIElement" name="Start" enabled="true" opacity="1" x="520" y="560"/>)";

        String ConfigText(const String& elements) {
            return Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="Screen"><components>
      <component type="UICanvasComponent" space="SceneView"><elements>{}</elements></component>
    </components></node></nodes></scene></scenes></SceneManager>)",
                          elements);
        }

        String Joined(std::initializer_list<const char*> parts) {
            String text;
            for (const char* part : parts) {
                text += part;
            }
            return text;
        }

        constexpr unsigned kWithComments = pugi::parse_default | pugi::parse_comments;

        /// The `<elements>` of the canvas of @p document
        pugi::xml_node ElementsOf(const pugi::xml_document& document) {
            return document.child("SceneManager").child("scenes").child("scene").child("nodes").child("node").child("components").child("component").child("elements");
        }

        /// What `<elements>` holding @p elements is compared as
        String Expected(const String& elements) {
            pugi::xml_document document;
            const String text = ConfigText(elements);
            EXPECT_TRUE(document.load_string(text.c_str(), kWithComments));
            return XmlFieldDiff::CompactText(ElementsOf(document));
        }

        IntrusivePtr<UIElement> NewElement(const char* name, float x) {
            auto element = New<UIElement>();
            element->name = PoolString::Intern(name);
            element->style.rect.x.value = x;
            return element;
        }

        class SceneCanvasSaveTest : public ::testing::Test {
        protected:
            void Load(const String& elements) {
                const String text = ConfigText(elements);
                ASSERT_TRUE(_document.load_string(text.c_str(), kWithComments));
                _manager = LoadText(text);
                ASSERT_TRUE(_manager);
            }

            static IntrusivePtr<SceneManager> LoadText(const String& text) {
                XmlDeserializer deserializer;
                if (!deserializer.LoadFromString(text)) {
                    return {};
                }
                auto manager = New<SceneManager>();
                manager->Deserialize(deserializer);
                EXPECT_FALSE(deserializer.HasErrors());
                manager->Initialize();
                return manager;
            }

            static SceneNode& Screen(SceneManager& manager) {
                Scene& scene = *manager.GetSceneByName("Main"_intern);
                return *scene.GetRootNode().GetChildren().front();
            }

            UICanvasComponent& Canvas() {
                return Require(Screen(*_manager).GetComponent<UICanvasComponent>());
            }

            /// Saves the scene and checks that the file then loads as the live one; returns the saved `<elements>` as compared
            String Save() {
                Vector<String> notes;
                EXPECT_TRUE(WriteSceneToConfig(_document.child("SceneManager"), *_manager->GetSceneByName("Main"_intern), nullptr, &notes));
                EXPECT_TRUE(notes.empty()) << (notes.empty() ? "" : notes.front().c_str());

                StringWriter writer;
                _document.save(writer, "", pugi::format_raw);
                const IntrusivePtr<SceneManager> reloaded = LoadText(writer.text);
                EXPECT_TRUE(reloaded && HoldsSameData(Screen(*_manager), Screen(*reloaded)));
                return XmlFieldDiff::CompactText(ElementsOf(_document));
            }

            struct StringWriter : pugi::xml_writer {
                String text;

                void write(const void* data, size_t size) override {
                    text.append(static_cast<const char*>(data), size);
                }
            };

            pugi::xml_document _document;
            IntrusivePtr<SceneManager> _manager;
        };

    }  // namespace

    TEST_F(SceneCanvasSaveTest, AnAddedElementLeavesTheOthersAsWrittenAndHoldsNoDefaults) {
        ASSERT_NO_FATAL_FAILURE(Load(Joined({kTitle, kBell, kOff, kStart})));
        Canvas()._elements.push_back(NewElement("Added", 7));

        EXPECT_EQ(Save(), Expected(Joined({kTitle, kBell, kOff, kStart, R"(<element type="UIElement" name="Added" x="7"/>)"})));
    }

    TEST_F(SceneCanvasSaveTest, ARemovedElementTakesNothingElseAndTheSwitchedOffOneStays) {
        ASSERT_NO_FATAL_FAILURE(Load(Joined({kTitle, kBell, kOff, kStart})));
        auto& elements = Canvas()._elements;
        elements.erase(elements.begin() + 1);

        // The comment above the title is no part of an element
        EXPECT_EQ(Save(), Expected(Joined({kTitle, kOff, kStart})));
    }

    TEST_F(SceneCanvasSaveTest, AReorderMovesOneElementAndKeepsTheRest) {
        ASSERT_NO_FATAL_FAILURE(Load(Joined({kTitle, kBell, kStart})));
        auto& elements = Canvas()._elements;
        elements[1].swap(elements[2]);

        const String saved = Save();

        const pugi::xml_node list = ElementsOf(_document);
        pugi::xml_document expected;
        ASSERT_TRUE(expected.load_string(ConfigText(Joined({kTitle, kBell, kStart})).c_str(), kWithComments));
        const auto written = [](pugi::xml_node elements, const char* name) { return XmlFieldDiff::CompactText(elements.find_child_by_attribute("element", "name", name)); };
        EXPECT_EQ(written(list, "Title"), written(ElementsOf(expected), "Title"));
        // Of the two that changed places one stays as the file spells it; the other is taken out and made again from the form, without its comments and spelling
        EXPECT_TRUE(written(list, "Bell") == written(ElementsOf(expected), "Bell") || written(list, "Start") == written(ElementsOf(expected), "Start")) << saved.c_str();
    }

    TEST_F(SceneCanvasSaveTest, AChildAndAComponentAddedInsideAnElementAreWrittenWithoutDefaults) {
        ASSERT_NO_FATAL_FAILURE(Load(Joined({kBell, kStart})));
        auto& start = *Canvas()._elements[1];
        start.children.push_back(NewElement("Glow", 3));
        start.AddComponent<UITextComponent>().text = "Start";

        const String added = R"(<element type="UIElement" name="Start" enabled="true" opacity="1" x="520" y="560"><children><element type="UIElement" name="Glow" x="3"/></children>)"
                             R"(<components><component type="UITextComponent" text="Start"/></components></element>)";
        EXPECT_EQ(Save(), Expected(Joined({kBell, added.c_str()})));
    }

    TEST_F(SceneCanvasSaveTest, TheLastChildTakenOutLeavesNoEmptyList) {
        ASSERT_NO_FATAL_FAILURE(Load(kBell));
        Canvas()._elements[0]->children.clear();

        const String saved = Save();

        EXPECT_FALSE(ElementsOf(_document).child("element").child("children")) << saved.c_str();
    }

    TEST_F(SceneCanvasSaveTest, AStructWithOneChangedMemberLoadsBackEqual) {
        ASSERT_NO_FATAL_FAILURE(Load(kStart));
        auto added = NewElement("Added", 0);
        added->box.shadow.blur = 6.0f;
        added->box.cornerRadius.topLeft = 4.0f;
        added->style.rect.margin.left = 2.0f;
        added->AddComponent<UITextComponent>().textColor.a = 128;
        Canvas()._elements.push_back(added);

        // Save() loads the file and compares it with the live canvas
        Save();
    }

    TEST_F(SceneCanvasSaveTest, ANodeFilePatchKeepsTheElementsAsWrittenToo) {
        const String text = Format(R"(<node name="Screen"><components><component type="UICanvasComponent"><elements>{}</elements></component></components></node>)", Joined({kOff, kTitle}));
        pugi::xml_document file;
        ASSERT_TRUE(file.load_string(text.c_str(), kWithComments));
        const auto normalForm = [](pugi::xml_node fileNode, pugi::xml_node out) {
            AppendNodeElement(out, *DeserializeNode(fileNode, "the node file"), {.skipDefaults = true});
            return true;
        };
        const IntrusivePtr<SceneNode> node = DeserializeNode(file.document_element(), "the node file");
        pugi::xml_document base;
        AppendNodeElement(base, *node, {.skipDefaults = true});
        Require(node->GetComponent<UICanvasComponent>())._elements.push_back(NewElement("Added", 7));
        pugi::xml_document current;
        AppendNodeElement(current, *node, {.skipDefaults = true});

        PatchNodeElement(file.document_element(), current.document_element(), base.document_element(), normalForm);

        pugi::xml_document expected;
        ASSERT_TRUE(expected.load_string(text.c_str(), kWithComments));
        pugi::xml_node list = expected.child("node").child("components").child("component").child("elements");
        list.append_child("element").append_attribute("type").set_value("UIElement");
        list.last_child().append_attribute("name").set_value("Added");
        list.last_child().append_attribute("x").set_value("7");
        EXPECT_EQ(XmlFieldDiff::CompactText(file.document_element()), XmlFieldDiff::CompactText(expected.document_element()));
    }

}  // namespace BECore::Tests
