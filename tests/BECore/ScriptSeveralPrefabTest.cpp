// An instance of a node file that holds several scripts: what a save of its scene writes, and that the file loads back as the node was

#include <BECore/Reflection/XmlFieldDiff.h>
#include <BECore/Scene/SceneConfigWriter.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptSeveralPrefabTest : public ScriptSceneTest {
        protected:
            ScriptSeveralPrefabTest() : ScriptSceneTest("script_several_prefab") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                MakeDirectory(_dir / "nodes");
                _loader = MakeDirectoryNodeLoader(_dir);
                for (const char* name : {"a", "b", "c"}) {
                    WriteScript(Format("{}.luau", name).c_str(), "S.fields = { speed = 1, label = 'none' }");
                }
            }

            String Script(const char* name, StringView values = {}) {
                const String path = VirtualPath(Format("{}.luau", name).c_str());
                return values.empty() ? Format(R"(<component type="ScriptComponent" script="{}"/>)", path)
                                      : Format(R"(<component type="ScriptComponent" script="{}"><values>{}</values></component>)", path, values);
            }

            static String Speed(const char* value) {
                return Format(R"(<item name="speed" type="number" value="{}"/>)", value);
            }

            /// The node file of `Actor`: a transform and then the components given
            void WriteActorFile(StringView components) {
                WriteFile(_dir / "nodes" / "Actor.xml", Format(R"(<node name="Actor"><components><component type="TransformComponent"/>{}</components></node>)", components));
            }

            /// The scene file holds @p nodes, and the scene is what it loads as
            void Open(StringView nodes) {
                const String text = Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}</nodes></scene></scenes></SceneManager>)", nodes);
                ASSERT_TRUE(_file.load_buffer(text.data(), text.size(), pugi::parse_default | pugi::parse_comments));
                Reload();
            }

            /// Makes the scene anew from the file
            void Reload() {
                pugi::xml_document expanded;
                expanded.reset(_file);
                const NodeExpansion result = ExpandNodeReferences(expanded.document_element(), _loader, true);
                ASSERT_TRUE(result.Ok()) << result.errors.front().c_str();
                ASSERT_TRUE(result.warnings.empty()) << result.warnings.front().c_str();
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromXmlNode(XmlNode{expanded.document_element()}));
                _manager = New<SceneManager>();
                _manager->Deserialize(reader);
                ASSERT_FALSE(reader.HasErrors());
                _manager->Initialize();
            }

            /// Saves the scene into the file and returns the notes of the writer
            Vector<String> Save() {
                Vector<String> notes;
                EXPECT_TRUE(WriteSceneToConfig(_file.document_element(), Require(_manager->GetSceneByName("Main"_intern)), &_loader, &notes));
                return notes;
            }

            /// Everything a file keeps of `Actor`
            String Data() {
                pugi::xml_document document;
                AppendNodeElement(document, Node("Actor"));
                return XmlFieldDiff::CompactText(document.document_element());
            }

            /// Saves with nothing to note, loads the file again and expects `Actor` as it was
            void SaveAndReload() {
                const String before = Data();
                const Vector<String> notes = Save();
                EXPECT_TRUE(notes.empty()) << notes.front().c_str() << "\n" << FileText().c_str();
                ASSERT_NO_FATAL_FAILURE(Reload());
                EXPECT_EQ(Data(), before) << FileText().c_str();
            }

            String FileText() const {
                return XmlFieldDiff::CompactText(_file.document_element());
            }

            /// The script number @p index of `Actor`, from 0
            ScriptComponent& ScriptAt(size_t index) {
                for (const IntrusivePtr<IComponent>& component : Node("Actor").GetComponents()) {
                    if (component->AllowsSeveral() && index-- == 0) {
                        return static_cast<ScriptComponent&>(*component);
                    }
                }
                ADD_FAILURE() << "no such script";
                static const IntrusivePtr<ScriptComponent> none = New<ScriptComponent>();
                return *none;
            }

            void SetSpeed(size_t script, const char* value) {
                ScriptAt(script)._values.SetEntries({{.name = "speed", .type = "number", .value = value}});
            }

            IntrusivePtr<ScriptComponent> MakeScript(const char* name) {
                auto component = New<ScriptComponent>();
                component->_script = VirtualPath(Format("{}.luau", name).c_str());
                return component;
            }

            static size_t Count(const String& text, StringView part) {
                size_t count = 0;
                for (size_t at = text.find(part.data(), 0, part.size()); at != String::npos; at = text.find(part.data(), at + part.size(), part.size())) {
                    ++count;
                }
                return count;
            }

            pugi::xml_document _file;
            NodeFileLoader _loader;
        };

        constexpr const char* kInstance = R"(<!-- the hero --><node ref="nodes/Actor"/>)";

    }  // namespace

    TEST_F(ScriptSeveralPrefabTest, ChangesOfSeveralScriptsStayPatchesOfTheReferenceByTheirFiles) {
        WriteActorFile(Format("{}{}", Script("a", Speed("2")), Script("b")));
        ASSERT_NO_FATAL_FAILURE(Open(kInstance));

        SetSpeed(1, "7");
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        const String changed = Format(R"(<patch-set at-path="components[script={}]">)", VirtualPath("b.luau"));
        EXPECT_TRUE(Has(FileText(), changed)) << FileText().c_str();

        Node("Actor").AddComponent(MakeScript("c"));
        Node("Actor").RemoveComponent(ScriptAt(0));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        EXPECT_TRUE(Has(FileText(), R"(<node ref="nodes/Actor">)")) << FileText().c_str();
        EXPECT_TRUE(Has(FileText(), "<!-- the hero -->")) << FileText().c_str();
        EXPECT_TRUE(Has(FileText(), Format(R"(<patch-remove at-path="components[script={}]"/>)", VirtualPath("a.luau")))) << FileText().c_str();
        EXPECT_TRUE(Has(FileText(), Format(R"(<patch-add at-path="components[script={}]">)", VirtualPath("c.luau")))) << FileText().c_str();
        const String saved = FileText();
        Save();
        EXPECT_EQ(FileText(), saved);
    }

    TEST_F(ScriptSeveralPrefabTest, AChildsScriptsAreNamedUnderItsPath) {
        WriteFile(_dir / "nodes" / "Actor.xml", Format(R"(<node name="Actor"><children><node name="Arm"><components>{}{}</components></node></children></node>)", Script("a"), Script("b")));
        ASSERT_NO_FATAL_FAILURE(Open(kInstance));

        Require(Node("Arm").GetComponent<ScriptComponent>())._values.SetEntries({{.name = "speed", .type = "number", .value = "3"}});
        Node("Arm").AddComponent(MakeScript("c"));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        EXPECT_TRUE(Has(FileText(), Format(R"(<patch-add at-path="children[Arm].components[script={}]">)", VirtualPath("c.luau")))) << FileText().c_str();
    }

    TEST_F(ScriptSeveralPrefabTest, ASecondScriptOverASingleOneKeepsTheOverrideOfTheFirst) {
        WriteActorFile(Script("a"));
        ASSERT_NO_FATAL_FAILURE(
            Open(Format(R"(<node ref="nodes/Actor"><components><!-- faster --><component type="ScriptComponent"><values>{}</values></component></components></node>)", Speed("5"))));

        Node("Actor").AddComponent(MakeScript("b"));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        EXPECT_TRUE(Has(FileText(), "<!-- faster -->")) << FileText().c_str();
        EXPECT_EQ(Count(FileText(), "patch-add"), 2u) << FileText().c_str();  // the element opens and closes
        EXPECT_EQ(Count(FileText(), "patch-set"), 0u) << FileText().c_str();

        Node("Actor").RemoveComponent(ScriptAt(1));
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_EQ(Count(FileText(), "patch-"), 0u) << FileText().c_str();
    }

    TEST_F(ScriptSeveralPrefabTest, AnOverrideByTypeStillMeansTheFirstAfterTheNodeFileGainsAScript) {
        WriteActorFile(Format("{}{}", Script("a"), Script("b")));
        ASSERT_NO_FATAL_FAILURE(Open(Format(R"(<!-- hero --><node ref="nodes/Actor"><components><component type="ScriptComponent"><values>{}</values></component></components></node>)", Speed("5"))));
        EXPECT_EQ(ScriptAt(0)._values.GetEntries().size(), 1u);
        EXPECT_TRUE(ScriptAt(1)._values.GetEntries().empty());

        // Back at what the node file says: nothing of the old spelling may write over it
        ScriptAt(0)._values.SetEntries({});
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
        EXPECT_TRUE(Has(FileText(), "<!-- hero -->")) << FileText().c_str();

        SetSpeed(0, "9");
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());
    }

    TEST_F(ScriptSeveralPrefabTest, PatchesByFileGiveWayWhenTheNodeFileHasOneScriptAgain) {
        WriteActorFile(Format("{}{}", Script("a"), Script("b")));
        ASSERT_NO_FATAL_FAILURE(Open(kInstance));
        SetSpeed(0, "5");
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        WriteActorFile(Script("a"));
        ASSERT_NO_FATAL_FAILURE(Reload());
        SetSpeed(0, "9");
        ASSERT_NO_FATAL_FAILURE(SaveAndReload());

        EXPECT_EQ(Count(FileText(), "patch-"), 0u) << FileText().c_str();
        EXPECT_TRUE(Has(FileText(), "<!-- the hero -->")) << FileText().c_str();
    }

    TEST_F(ScriptSeveralPrefabTest, WhatNoPathSaysIsWrittenInlineWithItsData) {
        WriteActorFile(Format("{}{}", Script("a"), Script("b")));

        const auto expectInline = [this](const char* what, FunctionRef<void()> change) {
            SCOPED_TRACE(what);
            ASSERT_NO_FATAL_FAILURE(Open(kInstance));
            change();
            const String before = Data();
            const Vector<String> notes = Save();
            ASSERT_EQ(notes.size(), 1u) << FileText().c_str();
            EXPECT_TRUE(Has(notes.front(), "written inline")) << notes.front().c_str();
            EXPECT_FALSE(Has(FileText(), "ref=")) << FileText().c_str();
            ASSERT_NO_FATAL_FAILURE(Reload());
            EXPECT_EQ(Data(), before) << FileText().c_str();
        };

        expectInline("a script without a file", [this] { Node("Actor").AddComponent(New<ScriptComponent>()); });
        expectInline("another order", [this] { Node("Actor").MoveComponent(ScriptAt(1), 1); });
        expectInline("two of one file that differ", [this] {
            Node("Actor").AddComponent(MakeScript("b"));
            SetSpeed(2, "4");
        });
    }

}  // namespace BECore::Tests
