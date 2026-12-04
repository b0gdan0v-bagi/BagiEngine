// What a tool and the inspector see of the bindings of a scene (BECore/Bindings): the control method `bindings_state` and the field `machines`.

#include <BECore/Bindings/BindingsComponent.h>
#include <BECore/Bindings/BindingsControl.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <Events/InputEvents.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        constexpr const char* kScenesXml = R"(
<SceneManager><scenes>
  <scene type="Scene" name="Main"><nodes>
    <node name="Group">
      <components/>
      <children>
        <node name="Logic"><components><component type="BindingsComponent"/></components></node>
      </children>
    </node>
    <node name="Idle"><components><component type="BindingsComponent" enabled="false"/></components></node>
  </nodes></scene>
</scenes></SceneManager>)";

        constexpr StringView kDocument = R"(<Bindings><context ui="BindingUi"/>
          <bindings>
            <binding id="word" on="ActionEvent" call="ui.SetVar" args="'word', event.action"/>
            <binding on="ActionEvent" when="event.action == 'Never'" call="ui.SetVar" args="'word', 'never'"/>
          </bindings>
          <machines>
            <machine id="screen" initial="menu"><states>
              <state id="menu"><transitions><transition to="over" on="ActionEvent" when="event.action == 'Next'"/></transitions></state>
              <state id="over"/>
            </states></machine>
          </machines>
        </Bindings>)";

    }  // namespace

    class BindingsControlTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            RegisterBindingsControl(_service);
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(kScenesXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            _manager->SetActiveScene("Main"_intern);
            EngineEnvironment::UseSceneManager(_manager);
        }

        void TearDown() override {
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
        }

        SceneNode& Node(StringView name) {
            Scene& scene = Require(_manager->GetSceneByName("Main"_intern));
            return Require(FindNodeBelow(scene.GetRootNode(), name));
        }

        BindingsComponent& Logic() {
            return Require(Node("Logic").GetComponent<BindingsComponent>());
        }

        void RunDocument() {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(kDocument));
            const auto linked = ReadBindings(reader, "control.xml");
            ASSERT_TRUE(linked.has_value());
            Logic().Use(*linked);
        }

        /// The answer of `bindings_state` as it was written
        String State() {
            const ControlReply reply = CallControlText(_service, ++_nextId, "bindings_state");
            return String(reply.Result().Raw());
        }

        /// `machine=state`, empty before the start
        String Field() {
            String text;
            for (const BindingCurrentState& machine : Logic().MachineStates()) {
                text += Format("{}={}", machine.machine.ToStringView(), machine.state.ToStringView());
            }
            return text;
        }

        ControlService _service;
        IntrusivePtr<SceneManager> _manager;
        int _nextId = 0;
    };

    TEST_F(BindingsControlTest, TheAnswerAndTheFieldFollowTheMachinesOfTheActiveScene) {
        const String idle = R"({"bindings":[],"document":"","loaded":false,"machines":[],"node":"Idle"})";
        ASSERT_NO_FATAL_FAILURE(RunDocument());

        EXPECT_EQ(State(), Format(R"({{"sets":[{{"bindings":[{{"calls":0,"id":"word","skips":0}},{{"calls":0,"skips":0}}],"document":"control.xml","loaded":true,)"
                                  R"("machines":[{{"id":"screen","ignored":0,"started":false,"transitions":0}}],"node":"Group/Logic"}},{}]}})",
                                  idle));
        EXPECT_EQ(Field(), "screen=");

        _manager->UpdateAll();
        EXPECT_EQ(Field(), "screen=menu");
        // No update follows: the field and the answer are current at once
        InputEvents::ActionEvent::Emit("Next"_intern);

        EXPECT_EQ(Field(), "screen=over");
        EXPECT_EQ(State(), Format(R"({{"sets":[{{"bindings":[{{"calls":1,"id":"word","skips":0}},{{"calls":0,"skips":0}}],"document":"control.xml","loaded":true,)"
                                  R"("machines":[{{"id":"screen","ignored":0,"started":true,"state":"over","transitions":1}}],"node":"Group/Logic"}},{}]}})",
                                  idle));
    }

    TEST_F(BindingsControlTest, WithoutASceneThereIsNothingToTell) {
        EngineEnvironment::UseSceneManager({});

        EXPECT_EQ(State(), R"({"sets":[]})");
    }

    TEST_F(BindingsControlTest, ASceneSavedWhileAMachineRunsHoldsNoMachines) {
        ASSERT_NO_FATAL_FAILURE(RunDocument());
        _manager->UpdateAll();
        ASSERT_EQ(Field(), "screen=menu");

        pugi::xml_document document;
        pugi::xml_node nodes = document.append_child("nodes");
        AppendNodeElement(nodes, Node("Logic"));
        const String saved = XmlText(nodes);

        EXPECT_NE(saved.find("BindingsComponent"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("machines"), String::npos) << saved.c_str();
        EXPECT_EQ(saved.find("screen"), String::npos) << saved.c_str();
    }

}  // namespace BECore::Tests
