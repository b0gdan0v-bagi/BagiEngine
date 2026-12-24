// Several ScriptComponents on one node: what a node keeps, the order they run in however the node came to be, and that each is on its own

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/ScriptSceneFixture.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        class ScriptSeveralTest : public ScriptSceneTest {
        protected:
            ScriptSeveralTest() : ScriptSceneTest("script_several") {}

            void SetUp() override {
                ScriptSceneTest::SetUp();
                FileSystem& files = CoreManager::GetFileSystem();
                _engineLayers = files.GetMountLayers(MountPoints::config);
                MakeDirectory(_dir / "config");
                MakeDirectory(_dir / "config" / "nodes");
                ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
                FrameArena::Advance();
                for (const char* name : {"a", "b", "c", "d", "e"}) {
                    WriteNamedScript(name);
                }
            }

            // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
            void TearDown() override {
                FileSystem& files = CoreManager::GetFileSystem();
                files.Unmount(MountPoints::config);
                for (const Path& layer : _engineLayers) {
                    EXPECT_TRUE(files.Mount(MountPoints::config, layer));
                }
                ScriptSceneTest::TearDown();
            }

            /// `<name>.luau`, whose hooks note `<name>+` at its start, `<name>~` in a fixed step, `<name>` in a frame and `<name>-` at its stop
            void WriteNamedScript(const char* name) {
                WriteScript(Format("{}.luau", name).c_str(),
                            Format("function S:start() self:note('{0}+') end\nfunction S:fixedUpdate() self:note('{0}~') end\nfunction S:update() self:note('{0}') end\n"
                                   "function S:stop() self:note('{0}-') end",
                                   name));
            }

            String Component(const char* name) {
                return Format(R"(<component type="ScriptComponent" script="{}"/>)", VirtualPath(Format("{}.luau", name).c_str()));
            }

            /// A node `Actor` with a transform and then the components given
            static String Actor(StringView components) {
                return Format(R"(<node name="Actor"><components><component type="TransformComponent"/>{}</components></node>)", components);
            }

            String ThreeScripts() {
                return Actor(Format("{}{}{}", Component("a"), Component("b"), Component("c")));
            }

            IntrusivePtr<ScriptComponent> MakeScript(const char* name) {
                auto component = New<ScriptComponent>();
                component->_script = VirtualPath(Format("{}.luau", name).c_str());
                return component;
            }

            static Vector<ScriptComponent*> ScriptsOf(const SceneNode& node) {
                Vector<ScriptComponent*> scripts;
                for (const IntrusivePtr<IComponent>& component : node.GetComponents()) {
                    if (component->GetTypeMeta().typeName == ScriptComponent::GetStaticTypeName()) {
                        scripts.push_back(static_cast<ScriptComponent*>(component.Get()));
                    }
                }
                return scripts;
            }

        private:
            Vector<Path> _engineLayers;
        };

    }  // namespace

    TEST_F(ScriptSeveralTest, TheyStartAndUpdateInTheirOrderOnTheNodeAfterEveryChangeOfIt) {
        Load(ThreeScripts());
        Frame();
        EXPECT_EQ(TakeNotes(), "a+ a~ b+ b~ c+ c~ a b c");

        SceneNode& actor = Node("Actor");
        actor.AddComponent(MakeScript("d"));
        Frame();
        EXPECT_EQ(TakeNotes(), "a~ b~ c~ d+ d~ a b c d");

        ASSERT_TRUE(actor.InsertComponent(MakeScript("e"), 0));
        Frame();
        EXPECT_EQ(TakeNotes(), "e+ e~ a~ b~ c~ d~ e a b c d");

        // No instance stops or starts again for a move
        ASSERT_TRUE(actor.MoveComponent(*ScriptsOf(actor).back(), 0));
        Frame();
        EXPECT_EQ(TakeNotes(), "d~ e~ a~ b~ c~ d e a b c");

        actor.RemoveComponent(*ScriptsOf(actor)[3]);
        Frame();
        EXPECT_EQ(TakeNotes(), "b- d~ e~ a~ c~ d e a c");
    }

    TEST_F(ScriptSeveralTest, OneAddedWhileTheyRunTakesNoTurnFromTheOthers) {
        WriteScript("adder.luau", "function S:update() self:note('adder') if not self.added then self.added = true self:find('Log', 'ScriptProbeComponent'):Drop() end end");
        Load(Actor(Format("{}{}{}", Component("a"), Component("adder"), Component("c"))));
        Log().onDrop = [this] { Node("Actor").AddComponent(MakeScript("d")); };

        Frame();
        EXPECT_EQ(TakeNotes(), "a+ a~ c+ c~ a adder c");
        Frame();
        EXPECT_EQ(TakeNotes(), "a~ c~ d+ d~ a adder c d");
    }

    TEST_F(ScriptSeveralTest, EachHasItsOwnValuesErrorEnabledAndStop) {
        WriteFile(_dir / "tag.luau", R"(local S = { fields = { tag = "none", explode = false } }
function S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(self.tag .. text) end
function S:update()
    if self.explode then error("boom") end
    self:note("")
end
function S:stop() self:note("-") end
return S
)");
        const auto tagged = [this](StringView values) { return Format(R"(<component type="ScriptComponent" script="{}"><values>{}</values></component>)", VirtualPath("tag.luau"), values); };
        Load(Actor(Format("{}{}{}", tagged(R"(<item name="tag" type="string" value="one"/>)"),
                          tagged(R"(<item name="tag" type="string" value="two"/><item name="explode" type="boolean" value="true"/>)"), tagged(R"(<item name="tag" type="string" value="three"/>)"))));
        const Vector<ScriptComponent*> scripts = ScriptsOf(Node("Actor"));
        ASSERT_EQ(scripts.size(), 3u);

        Frame();
        EXPECT_EQ(TakeNotes(), "one three");
        EXPECT_EQ(scripts[0]->_error, "");
        EXPECT_TRUE(Has(scripts[1]->_error, "boom")) << scripts[1]->_error.c_str();
        EXPECT_EQ(scripts[2]->_error, "");

        scripts[0]->SetEnabled(false);
        Frame();
        EXPECT_EQ(TakeNotes(), "three");

        Node("Actor").RemoveComponent(*scripts[2]);
        Node("Actor").RemoveComponent("ScriptComponent"_intern);  // the first of the type
        EXPECT_EQ(TakeNotes(), "three- one-");
        ASSERT_EQ(ScriptsOf(Node("Actor")).size(), 1u);
        EXPECT_TRUE(Has(ScriptsOf(Node("Actor")).front()->_error, "boom"));
    }

    TEST_F(ScriptSeveralTest, ASaveAndReloadGivesTheSameScriptsInTheSameOrder) {
        Load(Actor(Format("{}{}{}", Component("b"), Component("a"), Component("b"))));
        ScriptsOf(Node("Actor")).back()->SetEnabled(false);
        pugi::xml_document saved;
        AppendNodeElement(saved, Node("Actor"));
        const String text = XmlText(saved);

        Load(text);
        pugi::xml_document again;
        AppendNodeElement(again, Node("Actor"));
        EXPECT_EQ(XmlText(again), text);
        Frame();
        EXPECT_EQ(TakeNotes(), "b+ b~ a+ a~ b a");
    }

    TEST_F(ScriptSeveralTest, ACopyOfTheNodeRunsThemInTheSameOrder) {
        Load(ThreeScripts());
        const IntrusivePtr<SceneNode> copy = Root().TryGetScene()->DuplicateNode(Node("Actor"));
        ASSERT_TRUE(copy);
        Root().RemoveChild(&Node("Actor"));
        TakeNotes();

        Frame();
        EXPECT_EQ(TakeNotes(), "a+ a~ b+ b~ c+ c~ a b c");
    }

    TEST_F(ScriptSeveralTest, AnInstanceASpawnAndACloneRunThemInTheNodesOrder) {
        WriteFile(_dir / "config" / "nodes" / "Several.xml",
                  Format(R"(<node contentVersion="{}" name="Several"><components>{}{}</components></node>)", kContentVersion, Component("a"), Component("b")));
        WriteScript("spawner.luau", "function S:start() local made = self:spawn('nodes/Several', '') self:clone(made, '') end");
        Load("");
        ASSERT_TRUE(Root().TryGetScene()->InstantiateNode("nodes/Several"));
        Frame();
        EXPECT_EQ(TakeNotes(), "a+ a~ b+ b~ a b");

        Root().RemoveChild(&Node("Several"));
        TakeNotes();
        Root().AddChild("Spawner"_intern)->AddComponent(MakeScript("spawner"));
        Frame();
        TakeNotes();
        Frame();
        EXPECT_EQ(TakeNotes(), "a~ b~ a~ b~ a b a b");
    }

    TEST_F(ScriptSeveralTest, OfAnyOtherTypeANodeStillKeepsOne) {
        Load(Actor(Component("a")));
        SceneNode& actor = Node("Actor");
        const IntrusivePtr<TransformComponent> first = actor.GetComponent<TransformComponent>();

        EXPECT_FALSE(actor.InsertComponent(New<TransformComponent>(), 0));
        actor.AddComponent(New<TransformComponent>());
        EXPECT_EQ(actor.GetComponents().size(), 2u);
        EXPECT_NE(actor.GetComponent<TransformComponent>(), first);
        EXPECT_FALSE(actor.MoveComponent(*first, 0));

        const IntrusivePtr<SceneNode> loaded = New<SceneNode>();
        EXPECT_TRUE(loaded->AppendLoadedComponent(MakeScript("a")));
        EXPECT_TRUE(loaded->AppendLoadedComponent(MakeScript("b")));
        EXPECT_TRUE(loaded->AppendLoadedComponent(New<TransformComponent>()));
        EXPECT_FALSE(loaded->AppendLoadedComponent(New<TransformComponent>()));
        EXPECT_EQ(loaded->GetComponents().size(), 3u);
    }

}  // namespace BECore::Tests
