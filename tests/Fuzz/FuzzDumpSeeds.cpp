#include <BECore/Dump/StateDumpFile.h>
#include <Fuzz/FuzzChecks.h>
#include <Fuzz/FuzzSeeds.h>
#include <Fuzz/FuzzTargets.h>

namespace BECore::Fuzz {

    namespace {

        constexpr const char* kDumpFolder = "state_dump";

        /// One scene with a node of a file's kind and the run values a writer adds
        constexpr StringView kSceneBody = R"(<scenes active="Main"><scene name="Main"><node name="root">
  <children>
    <node name="Box" layer="2" run-visible="false" run-drawKey="7" run-editorFlags="1">
      <components>
        <component type="TransformComponent" x="1" y="2" scaleX="2" enabled="true"><rotation x="0" y="0" z="0" w="1"/></component>
        <component type="RectComponent" width="30" height="40"/>
      </components>
    </node>
  </children>
</node></scene></scenes>)";

        /// Components with what they keep outside their fields, below a `<node>` that has children too
        constexpr StringView kRunStateBody = R"(<scenes active="Main"><scene name="Main"><node name="root">
  <components><component type="ChangeToRandomColorDebugComponent"/></components>
  <runState><component type="ChangeToRandomColorDebugComponent"><rng seed="789" counter="18446744073709551615"/></component></runState>
  <children><node name="Box"/></children>
</node></scene></scenes>)";

        /// Scripts that ran, with each kind of value `save` can give, and one that an error had stopped
        constexpr StringView kScriptBody = R"(<scenes active="Main"><scene name="Main"><node name="root">
  <components><component type="ScriptComponent" script="assets/scripts/player.luau"/></components>
  <runState><component type="ScriptComponent" random="18446744073709551615"><state type="Table"><entries>
    <entry index="1" type="Number" value="-0.5"/>
    <entry key="alive" type="Boolean" value="true"/>
    <entry key="at" type="Float3" x="1" y="-2" z="0.25"/>
    <entry key="bag" type="Table"><entries><entry index="-3" type="Text" value="key&#10;of &lt;gold&gt;"/></entries></entry>
  </entries></state></component></runState>
  <children><node name="Stopped">
    <components><component type="ScriptComponent" script="assets/scripts/door.luau"/></components>
    <runState><component type="ScriptComponent" error="assets/scripts/door.luau:3: boom"/></runState>
  </node></children>
</node></scene></scenes>)";

        /// The parts of the run: a clock in the middle of a fixed step, variables, open windows and a queue
        constexpr StringView kRunBody = R"(<clock totalTime="12.5" frameCount="750" accumulator="0.005" fixedDeltaTime="0.016666666666666666" timeScale="2"/>
<uiVars><var name="coins" value="120"/><var name="title" value="Level &lt;1&gt;&#10;"/></uiVars>
<uiWindows><open window="shop" fromQueue="false"/><open window="reward" fromQueue="true"/><queued window="reward" value="gold"/></uiWindows>)";

        /// What an app with the hook keeps, a generator among it
        constexpr StringView kAppBody = R"(<app counter="5"><rng seed="789" counter="2"/></app>)";

        /// Generated nodes below generated nodes, siblings of one name among them, and a second scene
        constexpr StringView kGeneratedBody = R"(<scenes active="Hud"><scene name="Main"><node name="root">
  <children>
    <node name="Maker">
      <children>
        <node name="Made" run-generated="true">
          <components><component type="TransformComponent" x="3"/></components>
          <children><node name="Deeper" run-generated="true"/></children>
        </node>
        <node name="Made" run-generated="true"/>
      </children>
    </node>
  </children>
</node></scene><scene name="Hud"><node name="root"/></scene></scenes>)";

        /// The dump the engine's writer makes of @p scenes and kRunBody, with the stamps of the build replaced by the tokens, so a release changes no seed
        String DumpText(StringView scenes) {
            StateDump dump;
            dump.app = kFuzzDumpApp;
            dump.unsaved.push_back({"physics velocities", "the dump holds what reflected fields hold"});
            const String body = Format("{}{}", scenes, kRunBody);
            FUZZ_CHECK(dump.body.load_buffer(body.data(), body.size(), pugi::parse_default | pugi::parse_fragment));
            const auto written = SerializeStateDump(dump);
            FUZZ_CHECK(written.has_value());

            String text = *written;
            // The stamps are the attributes of the root, which is the first element
            for (const auto& [attribute, token] : {Pair{StringView{"engineVersion="}, kDumpEngineToken}, Pair{StringView{"contentVersion="}, kDumpContentToken}}) {
                const size_t start = text.find(attribute.data(), 0, attribute.size()) + attribute.size() + 1;
                const size_t end = text.find('"', start);
                FUZZ_CHECK(end != String::npos);
                text.replace(start, end - start, token.data(), token.size());
            }
            return text;
        }

        /// @p text with the first @p from replaced by @p to, which has to be there
        String With(String text, StringView from, StringView to) {
            const size_t at = text.find(from.data(), 0, from.size());
            FUZZ_CHECK(at != String::npos);
            text.replace(at, from.size(), to.data(), to.size());
            return text;
        }

    }  // namespace

    void AddStateDumpSeeds(Vector<FuzzSeedFile>& seeds) {
        const String good = DumpText(kSceneBody);
        seeds.push_back({kDumpFolder, "dump-scene.xml", TextBytes(good)});
        seeds.push_back({kDumpFolder, "dump-generated.xml", TextBytes(DumpText(kGeneratedBody))});
        seeds.push_back({kDumpFolder, "dump-run-state.xml", TextBytes(DumpText(kRunStateBody))});
        seeds.push_back({kDumpFolder, "dump-script-state.xml", TextBytes(DumpText(kScriptBody))});
        seeds.push_back({kDumpFolder, "dump-app.xml", TextBytes(DumpText(Format("{}{}", kSceneBody, kAppBody)))});

        // Refused, each for one stamp: no build has a format, an engine or a content version of zero
        seeds.push_back({kDumpFolder, "other-format.xml", TextBytes(With(good, "<stateDump version=\"1\"", "<stateDump version=\"0\""))});
        seeds.push_back({kDumpFolder, "other-engine.xml", TextBytes(With(good, kDumpEngineToken, "0.0.0"))});
        seeds.push_back({kDumpFolder, "other-content.xml", TextBytes(With(good, kDumpContentToken, "0"))});
        seeds.push_back({kDumpFolder, "other-app.xml", TextBytes(With(good, kFuzzDumpApp, "OtherApp"))});
    }

}  // namespace BECore::Fuzz
