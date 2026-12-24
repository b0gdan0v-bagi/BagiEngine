// How a script reaches the UI elements of a canvas by name, and their components (LuauHost): `self:element`, `node:element`, `element:component`

#include <BECore/Control/ControlService.h>
#include <BECore/Edit/SceneEditHistory.h>
#include <BECore/FileSystem/FakeFileWatchBackend.h>
#include <BECore/FileSystem/FileWatcher.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/SceneControlLists.h>
#include <BECore/ScriptSceneFixture.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIDocumentHotReload.h>
#include <BECore/UI/UITextComponent.h>
#include <Common/AllocCheck.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        /// The elements of the canvas of `Hud`: `Total`, which has a text, inside the panel `Bar`
        constexpr StringView kElements = R"(<element type="UIPanel" name="Bar" width="200" height="80"><children>
<element type="UIElement" name="Total" width="100" height="40" color="10,20,30,255"><components><component type="UITextComponent" text="0"/></components></element>
</children></element>)";

        class ScriptElementTest : public ScriptSceneTest {
        protected:
            ScriptElementTest() : ScriptSceneTest("script_element") {}

            /// The script file @p name whose chunk also has `code(f)`: `ok`, or the status name of what @p f raised
            void WriteElementScript(const char* name, StringView body) {
                WriteScript(name, Format("{}{}", kCode, body));
            }

            static constexpr StringView kCode = R"(
local function code(f)
    local ok, message = pcall(f)
    return ok and "ok" or (string.match(message, ": ([%a_]+): ") or message)
end
)";

            /// Holds `Total` and its text from `start`, and on each action says what a read of each gives
            void WriteHolder(const char* name) {
                WriteElementScript(name, R"(
function S:start()
    self.total = self:node('Hud'):element('Total')
    self.text = self.total:component('UITextComponent')
    self:on('ActionEvent', self.look)
end
function S:look()
    self:note(code(function() return self.total.opacity end) .. ' ' .. code(function() return self.text.text end))
end)");
            }

            static String Canvas(StringView elements = kElements, StringView source = {}) {
                const String file = source.empty() ? String() : Format(R"( source="{}")", source);
                return Format(R"(<component type="UICanvasComponent" space="Screen" scaleMode="ConstantPixelSize"{}><elements>{}</elements></component>)", file, elements);
            }

            /// The node `Hud` with the canvas and, when one is given, a script on it
            String Hud(const char* script = nullptr, StringView canvas = {}) {
                const String shown = canvas.empty() ? Canvas() : String(canvas);
                return script != nullptr ? ScriptNode("Hud", script, shown) : Format(R"(<node name="Hud"><components>{}</components></node>)", shown);
            }

            UICanvasComponent& HudCanvas() {
                return Require(Node("Hud").GetComponent<UICanvasComponent>());
            }

            UIElement& Element(StringView name) {
                return Require(HudCanvas().GetRoot().FindByName(PoolString::Intern(name)));
            }

            String Text(StringView name) {
                return Require(Element(name).GetComponent<UITextComponent>()).text;
            }

            void LayOut() {
                HudCanvas().UpdateLayout(800.0f, 600.0f);
            }

            static void Poke() {
                InputEvents::ActionEvent::Emit("Poke"_intern);
            }

            String PokeAndTake() {
                Poke();
                return TakeNotes();
            }
        };

    }  // namespace

    TEST_F(ScriptElementTest, AnElementAndItsComponentAreReadAndWrittenAsObjectsAndTheScreenLaysOutAgain) {
        WriteScript("hud.luau", R"(
function S:start() self:on('ActionEvent', self.act) end
function S:act()
    local total = self:element('Total')
    local text = total:component('UITextComponent')
    -- `style` is a struct that is no value of its own, so its members are named by path, as of any object
    self:note(`{total.name} {total.opacity} {bagi.get(total, 'style.visible')} {total.color.r > 0} {text.text}`)
    total.opacity = 0.5
    bagi.set(total, 'style.visible', false)
    total.color = '#ff000080'
    text.text = '5'
    self:note(`{total.opacity} {bagi.get(total, 'style.visible')} {text.text}`)
    local again = self:node():element('Total')
    self:note(`{total == again} {text == again:component('UITextComponent')} {total == self:element('Bar')}`)
end)");
        Load(Hud("hud.luau"));
        Frame();
        LayOut();
        const uint32_t runs = HudCanvas().GetLayout().GetLayoutRuns();

        Poke();

        EXPECT_EQ(Script("Hud")._error, "");
        EXPECT_EQ(TakeNotes(), "Total 1 true true 0 0.5 false 5 true true false");
        EXPECT_EQ(Element("Total").opacity, 0.5f);
        EXPECT_FALSE(Element("Total").style.visible);
        EXPECT_EQ(Element("Total").color.r, 255);
        EXPECT_EQ(Element("Total").color.a, 128);
        EXPECT_EQ(Text("Total"), "5");
        LayOut();
        EXPECT_EQ(HudCanvas().GetLayout().GetLayoutRuns(), runs + 1);
        EXPECT_TRUE(Element("Total").rect.IsEmpty()) << "hidden by the write";
    }

    TEST_F(ScriptElementTest, NoCanvasNoElementAndNoComponentAreNilAndAWrongUseSaysItsStatus) {
        WriteElementScript("hud.luau", R"(
function S:start()
    local absent = `an-element-nobody-has-{1}`
    self:note(`{self:element(absent)} {self:element('')} {self:node('Log'):element('Total')}`)
    local total = self:element('Total')
    self:note(tostring(total:component('UIImageComponent')))
    self:note(code(function() return total:component(5) end))
    self:note(code(function() total.component = 1 end))
    self:note(code(function() total.component(total:component('UITextComponent'), 'UITextComponent') end))
    self:note(code(function() return self:element(1) end))
    self:note(code(function() return self:node():element() end))
end)");
        // A node without a canvas asks of its own
        WriteScript("plain.luau", "function S:start() assert(self:element('Total') == nil) end");
        Load(Format("{}{}", ScriptNode("Plain", "plain.luau"), Hud("hud.luau")));
        Frame();

        EXPECT_EQ(Script("Hud")._error, "");
        EXPECT_EQ(Script("Plain")._error, "");
        EXPECT_EQ(TakeNotes(), "nil nil nil nil bad_arguments read_only bad_arguments bad_arguments bad_arguments");
        EXPECT_FALSE(PoolString::Find(StringView("an-element-nobody-has-1")).has_value());
    }

    TEST_F(ScriptElementTest, AnElementOfAScreenFileAndOfACloneMadeThisFrameIsFound) {
        WriteFile(_dir / "screen.ui.xml", R"(<ui><elements><element type="UIElement" name="FromFile" width="10" height="10"/></elements></ui>)");
        WriteScript("caller.luau", R"(
function S:start()
    local hud = self:node('Hud')
    self:note(hud:element('FromFile').name)
    local copy = self:clone(hud, '', 'Copy')
    local total = copy:element('Total')
    self:note(`{total.name} {total == hud:element('Total')}`)
    total.opacity = 0.25
    self:note(`{total.opacity} {hud:element('Total').opacity}`)
end)");
        Load(Format("{}{}", Hud(nullptr, Canvas(kElements, VirtualPath("screen.ui.xml"))), ScriptNode("Caller", "caller.luau")));
        Frame();

        EXPECT_EQ(Script("Caller")._error, "");
        EXPECT_EQ(TakeNotes(), "FromFile Total false 0.25 1");
    }

    TEST_F(ScriptElementTest, AnElementThatLeftTheTreeIsStaleOnceTheCanvasIsToldAndAComponentThatLeftItsElementToo) {
        WriteHolder("holder.luau");
        Load(Format("{}{}", Hud(), ScriptNode("Holder", "holder.luau")));
        Frame();
        EXPECT_EQ(PokeAndTake(), "ok ok");

        // Moved, not removed
        const IntrusivePtr<UIElement> total(&Element("Total"));
        Element("Bar").children.clear();
        HudCanvas().GetRoot().children.push_back(total);
        HudCanvas().Invalidate();
        EXPECT_EQ(PokeAndTake(), "ok ok");

        total->components.clear();
        HudCanvas().Invalidate();
        EXPECT_EQ(PokeAndTake(), "ok stale_handle");

        HudCanvas().GetRoot().children.pop_back();
        HudCanvas().Invalidate();
        EXPECT_EQ(PokeAndTake(), "stale_handle stale_handle");
    }

    TEST_F(ScriptElementTest, AnElementOfARemovedNodeIsStaleAndSoIsWhatWasTakenFromIt) {
        WriteElementScript("holder.luau", R"(
function S:start()
    local hud = self:node('Hud')
    local total = hud:element('Total')
    local component, find = total.component, hud.element
    hud:remove()
    self:note(code(function() return total.opacity end))
    self:note(code(function() total.opacity = 1 end))
    self:note(code(function() return bagi.get(total, 'style.visible') end))
    self:note(code(function() return component(total, 'UITextComponent') end))
    self:note(code(function() return find(hud, 'Total') end))
end)");
        Load(Format("{}{}", Hud(), ScriptNode("Holder", "holder.luau")));
        Frame();

        EXPECT_EQ(Script("Holder")._error, "");
        EXPECT_EQ(TakeNotes(), "stale_handle stale_handle stale_handle stale_handle stale_handle");
    }

    TEST_F(ScriptElementTest, AnElementThatAnEditOfTheSceneRemovesIsStale) {
        WriteHolder("holder.luau");
        Load(Format("{}{}", Hud(), ScriptNode("Holder", "holder.luau")));
        Frame();
        ControlService service;
        SceneEditHistory history;
        Scene* const scene = Root().TryGetScene();
        RegisterSceneListsControl(service, [scene] { return scene; }, history, [] { return true; });
        const IntrusivePtr<ControlClient> client = service.OpenLocalClient("tool");

        ControlReply reply;
        service.Post(
            MakeRequestText(1, "scene_list_remove", R"({"node":"Hud","component":"UICanvasComponent","path":"elements","at":0})"),
            [&reply](const String& text) { reply = ControlReply(StringView(text)); }, client);
        service.Drain();
        ASSERT_TRUE(reply.IsOk()) << reply.ErrorMessage().c_str();

        EXPECT_EQ(PokeAndTake(), "stale_handle stale_handle");
    }

    TEST_F(ScriptElementTest, ARebuiltScreenFileLeavesTheOldElementStaleAndTheNameFindsTheNewOne) {
        // The reload takes in the `assets` mount only, so the folder is a layer of it for this case
        constexpr StringView kScreen = "assets/script_element_screen.ui.xml";
        const Path screen = _dir / "script_element_screen.ui.xml";
        const auto write = [&screen](StringView text) {
            WriteFile(screen, Format(R"(<ui><elements><element type="UIElement" name="Total" width="10" height="10"><components>
<component type="UITextComponent" text="{}"/></components></element></elements></ui>)",
                                     text));
        };
        write("old");
        FileSystem& files = CoreManager::GetFileSystem();
        const Vector<Path> layers = files.GetMountLayers(MountPoints::assets);
        ASSERT_TRUE(files.Mount(MountPoints::assets, _dir));
        FileWatcher watcher(files);
        watcher.Start(New<FakeFileWatchBackend>());
        CoreManager::GetUIDocumentHotReload().StartWatching(watcher);

        WriteElementScript("holder.luau", R"(
function S:start()
    self.total = self:node('Hud'):element('Total')
    self:on('ActionEvent', self.look)
end
function S:look()
    self:note(code(function() return self.total.opacity end))
    self:note(self:node('Hud'):element('Total'):component('UITextComponent').text)
end)");
        Load(Format("{}{}", Hud(nullptr, Canvas({}, kScreen)), ScriptNode("Holder", "holder.luau")));
        EngineEnvironment::UseSceneManager(_manager);
        Frame();
        EXPECT_EQ(PokeAndTake(), "ok old");

        write("new");
        EXPECT_TRUE(CoreManager::GetUIDocumentHotReload().Reload(kScreen));
        EXPECT_EQ(PokeAndTake(), "stale_handle new");

        EngineEnvironment::UseSceneManager({});
        CoreManager::GetUIDocumentHotReload().StopWatching();
        watcher.Stop();
        CoreManager::GetResourceManager().ClearCache();
        files.Unmount(MountPoints::assets);
        for (const Path& layer : layers) {
            files.Mount(MountPoints::assets, layer);
        }
    }

    TEST_F(ScriptElementTest, ASteadyFrameThatLooksUpReadsAndWritesAllocatesNothing) {
        WriteScript("hud.luau", R"(
function S:start() self.hud = self:node() end
function S:update(dt)
    local total = self:element('Total')
    local text = total:component('UITextComponent')
    if not total.interactive and text.wrap and self.hud:element('Total').opacity > 0 then
        total.opacity = dt
    end
end)");
        Load(Hud("hud.luau"));
        for (int i = 0; i < 4; ++i) {
            Frame();
        }
        ASSERT_EQ(Script("Hud")._error, "");

        ExpectNoAllocations([this] {
            for (int i = 0; i < 16; ++i) {
                Frame();
            }
        });
        EXPECT_EQ(Element("Total").opacity, static_cast<float>(kStep));
    }

}  // namespace BECore::Tests
