#include <BECore/Control/ControlBuiltins.h>
#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonStreamSerializer.h>
#include <BECore/MethodLinkTest.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/ControlTestSupport.h>
#include <Common/EngineEnvironment.h>
#include <Common/JsonDoc.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using MethodLinkData::LinkTool;

    namespace {

        bool Contains(const String& text, StringView part) {
            return StringView(text.data(), text.size()).find(part) != StringView::npos;
        }

        /// `call_method` over a root that takes and gives links, with two loaded scenes to name nodes in
        class ReflectionControlLinkTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }

            void SetUp() override {
                XmlDeserializer reader;
                ASSERT_TRUE(reader.LoadFromString(R"(<SceneManager><scenes>
                    <scene type="Scene" name="Main"><nodes>
                        <node name="A"><components><component type="LinkProbeComponent"/></components></node>
                        <node name="B"><components><component type="LinkOtherComponent"/></components></node>
                    </nodes></scene>
                    <scene type="Scene" name="Other"><nodes><node name="C"/></nodes></scene>
                </scenes></SceneManager>)"));
                manager = New<SceneManager>();
                manager->Deserialize(reader);
                ASSERT_FALSE(reader.HasErrors());
                manager->Initialize();
                EngineEnvironment::UseSceneManager(manager);
                RegisterControlBuiltins(service);
                service.Roots().Register("tool", ControlRoot{[this] { return TypedRef::Of(tool); }});
            }

            void TearDown() override {
                EngineEnvironment::UseSceneManager({});
                manager.Reset();
            }

            SceneNode& Node(StringView scene, StringView name) {
                return Require(FindNodeBelow(Require(Require(manager).GetSceneByName(PoolString::Intern(scene))).GetRootNode(), name));
            }

            uint64_t IdOf(StringView name, StringView scene = "Main") {
                return Node(scene, name).GetRuntimeId();
            }

            ControlReply Call(StringView method, StringView argumentsText) {
                const String params = R"({{"root":"tool","method":"{}","arguments":{}}})"_format(method, argumentsText);
                return CallControlText(service, ++nextId, "call_method", params);
            }

            /// The text of the answer's `result` of a call that has to succeed; empty when the answer has none
            String ResultOfCall(StringView method, StringView argumentsText) {
                const ControlReply reply = Call(method, argumentsText);
                EXPECT_TRUE(reply.IsOk()) << String(method).c_str() << ": " << reply.ErrorMessage().c_str();
                const JsonView result = MemberOf(reply.Result(), "result");
                return result.IsValid() ? String(result.Raw().data(), result.Raw().size()) : String();
            }

            /// A call refused as `bad_arguments` with @p part in the message, and the method not run
            void ExpectRefused(StringView method, StringView argumentsText, StringView part) {
                const int32_t before = tool.calls;
                const ControlReply reply = Call(method, argumentsText);
                EXPECT_EQ(reply.ErrorCode(), "bad_arguments") << String(argumentsText).c_str();
                EXPECT_TRUE(Contains(reply.ErrorMessage(), part)) << String(argumentsText).c_str() << ": " << reply.ErrorMessage().c_str();
                EXPECT_EQ(tool.calls, before) << String(argumentsText).c_str();
            }

            IntrusivePtr<SceneManager> manager;
            ControlService service;
            LinkTool tool;
            int64_t nextId = 0;
        };

    }  // namespace

    TEST_F(ReflectionControlLinkTest, ANodeGoesInAndOutByItsIdFromAnyLoadedScene) {
        for (const uint64_t id : {IdOf("A"), IdOf("C", "Other")}) {
            EXPECT_EQ(ResultOfCall("Echo", R"({{"node":{}}})"_format(id)), "{}"_format(id));
        }
    }

    TEST_F(ReflectionControlLinkTest, AComponentGoesInAsNodeAndClassAndComesOutTheSameWay) {
        const uint64_t a = IdOf("A");
        const String probe = R"({{"component":"LinkProbeComponent","node":{}}})"_format(a);
        EXPECT_EQ(ResultOfCall("Probe", R"({{"probe":{{"node":{}}}}})"_format(a)), probe);
        EXPECT_EQ(ResultOfCall("Probe", R"({{"probe":{}}})"_format(probe)), probe);

        const String other = R"({{"component":"LinkOtherComponent","node":{}}})"_format(IdOf("B"));
        EXPECT_EQ(ResultOfCall("Any", R"({{"component":{}}})"_format(other)), other);
    }

    TEST_F(ReflectionControlLinkTest, AStructAndAListCarryLinks) {
        const uint64_t a = IdOf("A");
        const uint64_t b = IdOf("B");
        const String probe = R"({{"component":"LinkProbeComponent","node":{}}})"_format(a);
        const String other = R"({{"component":"LinkOtherComponent","node":{}}})"_format(b);

        const String held = ResultOfCall("Hold", R"({{"holder":{{"node":{},"component":{},"nodes":[{},{}],"probe":{{"node":{}}},"count":2}}}})"_format(a, other, b, a, a));
        EXPECT_EQ(held, R"({{"node":{},"component":{},"nodes":[{},{}],"probe":{},"count":2}})"_format(a, other, b, a, probe));

        EXPECT_EQ(ResultOfCall("Probes", R"({{"probes":[{{"node":{}}},{}]}})"_format(a, probe)), "[{},{}]"_format(probe, probe));
        EXPECT_EQ(ResultOfCall("Many", R"({{"nodes":[{},{}]}})"_format(a, b)), "2");
    }

    TEST_F(ReflectionControlLinkTest, ANullLinkIsLeftOutOfTheAnswer) {
        EXPECT_EQ(ResultOfCall("Hold", R"({"holder":{"count":1}})"), R"({"nodes":[],"count":1})");
        EXPECT_EQ(ResultOfCall("Maybe", "{}"), "");
    }

    TEST_F(ReflectionControlLinkTest, AnOutListOfNodesIsTheResult) {
        const uint64_t a = IdOf("A");
        EXPECT_EQ(ResultOfCall("Twice", R"({{"node":{}}})"_format(a)), "[{},{}]"_format(a, a));
    }

    TEST_F(ReflectionControlLinkTest, ANodeThatIsGoneOrOnItsWayOutIsRefused) {
        const uint64_t a = IdOf("A");
        const String argument = R"({{"node":{}}})"_format(a);
        Require(Require(manager).GetSceneByName("Main"_intern)).RemoveNodeLater(Node("Main", "A"));
        ExpectRefused("Echo", argument, "There is no node");

        ExpectRefused("Echo", R"({"node":0})", "There is no node");
    }

    TEST_F(ReflectionControlLinkTest, AValueThatNamesNoLinkOfTheWantedClassIsRefused) {
        const uint64_t a = IdOf("A");
        const uint64_t b = IdOf("B");
        ExpectRefused("Probe", R"({{"probe":{{"node":{},"component":"LinkOtherComponent"}}}})"_format(b), "not a 'LinkProbeComponent'");
        ExpectRefused("Probe", R"({{"probe":{{"node":{}}}}})"_format(b), "has no component 'LinkProbeComponent'");
        ExpectRefused("Probe", R"({"probe":{"component":"LinkProbeComponent"}})", "probe.node");
        ExpectRefused("Probe", R"({{"probe":{{"node":{},"extra":1}}}})"_format(a), "extra");
        ExpectRefused("Probe", R"({{"probe":{}}})"_format(a), "got the number");
        ExpectRefused("Any", R"({{"component":{{"node":{}}}}})"_format(a), "class of the component");

        ExpectRefused("Echo", R"({"node":"A"})", "wants a node id");
        ExpectRefused("Echo", R"({"node":null})", "got null");
        ExpectRefused("Echo", R"({"node":-1})", "wants a node id");
    }

    TEST_F(ReflectionControlLinkTest, AListOfLinksTakesNoElementThatNamesNone) {
        const uint64_t a = IdOf("A");
        ExpectRefused("Many", R"({{"nodes":[{},null]}})"_format(a), "got null");
        ExpectRefused("Many", R"({{"nodes":[{},{{}}]}})"_format(a), "got an object");
        ExpectRefused("Probes", R"({"probes":[null]})", "got null");
        ExpectRefused("Probes", R"({"probes":[{}]})", "node");
    }

    TEST_F(ReflectionControlLinkTest, AReaderWithNoResolverRefusesALinkAndAListOfThem) {
        const uint64_t a = IdOf("A");
        for (const auto& [method, arguments] : {Pair<StringView, String>{"Echo", R"({{"node":{}}})"_format(a)}, Pair<StringView, String>{"Many", R"({{"nodes":[{}]}})"_format(a)},
                                                Pair<StringView, String>{"Probe", R"({{"probe":{{"node":{}}}}})"_format(a)}}) {
            JsonDeserializer reader;
            ASSERT_TRUE(reader.Load(StringView(arguments)));
            String text;
            JsonWriter json(text);
            JsonStreamSerializer result(json);
            const auto called = CallMethod(TypedRef::Of(tool), method, reader, result);
            ASSERT_FALSE(called.has_value()) << String(method).c_str();
            EXPECT_EQ(called.error().status, CallStatus::bad_arguments);
            EXPECT_TRUE(Contains(called.error().message, "no link")) << called.error().message.c_str();
        }
        EXPECT_EQ(tool.calls, 0);
    }

    TEST_F(ReflectionControlLinkTest, ADocumentHoldsALinkOnlyWhenAskedAndOnlyOfALiveNode) {
        const SceneNode& live = Node("Main", "A");
        const IntrusivePtr<SceneNode> loose = New<SceneNode>();
        const IComponent& probe = Require(live.GetComponent("LinkProbeComponent"));

        const auto written = [&](bool writesLinks) {
            String text;
            JsonWriter json(text);
            JsonStreamSerializer serializer(json);
            serializer.SetWritesLinks(writesLinks);
            serializer.WriteNodeLink("live", &live);
            serializer.WriteNodeLink("loose", loose.Get());
            serializer.WriteComponentLink("probe", &probe);
            serializer.Finish();
            return text;
        };

        EXPECT_EQ(written(false), "{}");
        EXPECT_EQ(written(true), R"({{"live":{},"probe":{{"component":"LinkProbeComponent","node":{}}}}})"_format(live.GetRuntimeId(), live.GetRuntimeId()));
    }

}  // namespace BECore::Tests
