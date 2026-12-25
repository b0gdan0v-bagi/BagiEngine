#pragma once

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/ScriptComponentTest.h>
#include <BECore/Time/Time.h>
#include <Common/MountedFolderTest.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Common/TestFiles.h>
#include <LuauHost/ScriptComponent.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// A scene built from XML whose scripts are files of a mounted folder, driven frame by frame; a probe on the node `Log` keeps their notes
    class ScriptSceneTest : public MountedFolderTest {
    protected:
        /// A power of two, so that sums of it are exact
        static constexpr double kStep = 1.0 / 64.0;

        /// Every script starts with this: its class `S` and a note into the probe of the node `Log`
        static constexpr StringView kPrelude = "local S = {} function S:note(text) self:find('Log', 'ScriptProbeComponent'):Note(text) end\n";

        static constexpr StringView kLogNode = R"(<node name="Log"><components><component type="ScriptProbeComponent"/></components></node>)";

        /// `code(f)` for a script: `ok`, or the status name of what @p f raised
        static constexpr StringView kCode = R"(
local function code(f)
    local ok, message = pcall(f)
    return ok and "ok" or (string.match(message, ": ([%a_]+): ") or message)
end
)";

        explicit ScriptSceneTest(const char* mountPoint) : MountedFolderTest(mountPoint) {}

        void SetUp() override {
            MountedFolderTest::SetUp();
            CoreManager::GetTime().Reset();
            CoreManager::GetTime().SetFixedDeltaTime(kStep);
        }

        void TearDown() override {
            _manager.Reset();
            CoreManager::GetTime().SetFixedDeltaTime(Time::kDefaultFixedDeltaTime);
            CoreManager::GetTime().Reset();
            MountedFolderTest::TearDown();
        }

        static bool Has(const String& text, StringView part) {
            return StringView(text.data(), text.size()).find(part) != StringView::npos;
        }

        /// The script file @p name: the prelude, @p body and `return S`
        void WriteScript(const char* name, StringView body) {
            WriteFile(_dir / name, Format("{}{}\nreturn S\n", kPrelude, body));
        }

        /// WriteScript() whose chunk also has kCode
        void WriteScriptWithCode(const char* name, StringView body) {
            WriteScript(name, Format("{}{}", kCode, body));
        }

        /// A node of the name with a ScriptComponent of the file @p script, a transform at @p x and whatever else is given
        String ScriptNode(StringView name, const char* script, StringView more = {}, float x = 0.0f) {
            return Format(R"(<node name="{}"><components><component type="TransformComponent" x="{}"/><component type="ScriptComponent" script="{}"/>{}</components></node>)", name, x,
                          VirtualPath(script), more);
        }

        void Load(StringView nodes) {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(Format(
                R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes>{}{}</nodes></scene><scene type="Scene" name="Other"><nodes/></scene></scenes></SceneManager>)", kLogNode, nodes)));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
        }

        void Frame() {
            CoreManager::GetTime().Advance(kStep);
            Require(_manager).UpdateAll();
        }

        SceneNode& Root() {
            return Require(Require(_manager).GetSceneByName("Main"_intern)).GetRootNode();
        }

        SceneNode& Node(StringView name) {
            return Require(FindNodeBelow(Root(), name));
        }

        ScriptProbeComponent& Log() {
            return Require(Node("Log").GetComponent<ScriptProbeComponent>());
        }

        ScriptComponent& Script(StringView node) {
            return Require(Node(node).GetComponent<ScriptComponent>());
        }

        /// The notes so far, joined by spaces, and forgotten
        static String TakeNotes(ScriptProbeComponent& log) {
            String text;
            for (const String& note : log.notes) {
                text += text.empty() ? "" : " ";
                text += note;
            }
            log.notes.clear();
            return text;
        }

        String TakeNotes() {
            return TakeNotes(Log());
        }

        IntrusivePtr<SceneManager> _manager;
    };

}  // namespace BECore::Tests
