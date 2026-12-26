// Links to nodes and components in reflected signatures and fields (Reflection/LinkTraits.h): what is callable, the hooks of a serializer and a reader, and
// that content holds none.

#include "MethodLinkTest.h"

#include <BECore/Control/ReflectionControl.h>
#include <BECore/Control/SchemaExport.h>
#include <BECore/Reflection/MethodCall.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/TestText.h>
#include <Generated/MethodLinkTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace MethodLinkData;

    static_assert(DescribeType<SceneNode*>().kind == TypeKind::Node);
    static_assert(DescribeType<const SceneNode*>().constPointee);
    static_assert(DescribeType<IComponent*>().kind == TypeKind::Component);
    static_assert(DescribeType<const LinkProbeComponent*>().kind == TypeKind::Component);
    static_assert(!Describable<int32_t*> && !Describable<const char*> && !Describable<void*>, "A pointer to anything else is no link");

    TEST(MethodLinkTest, CompileTimeChecks) {}

    namespace {

        struct WrittenLink {
            String name;
            const void* target = nullptr;

            bool operator==(const WrittenLink&) const = default;
        };

        /// An XML writer that names live objects: it records what the hooks are given
        class LinkRecorder final : public XmlSerializer {
        public:
            void WriteNodeLink(StringView name, const SceneNode* node) override {
                links.push_back({String(name), node});
            }

            void WriteComponentLink(StringView name, const IComponent* component) override {
                links.push_back({String(name), component});
            }

            Vector<WrittenLink> links;
        };

        /// An XML reader that names live objects by the text of an attribute
        class LinkReader final : public XmlDeserializer {
        public:
            bool ReadNodeLink(StringView name, SceneNode*& outNode) override {
                String text;
                if (!ReadAttribute(name, text)) {
                    return false;
                }
                const auto found = nodes.find(text);
                outNode = found != nodes.end() ? found->second : nullptr;
                return true;
            }

            bool ReadComponentLink(StringView name, StringView /*typeName*/, IComponent*& outComponent) override {
                String text;
                if (!ReadAttribute(name, text)) {
                    return false;
                }
                const auto found = components.find(text);
                outComponent = found != components.end() ? found->second : nullptr;
                return true;
            }

            HashMap<String, SceneNode*> nodes;
            HashMap<String, IComponent*> components;
        };

        /// Two nodes and a component of each class, under the names a `LinkReader` knows them by
        struct LinkWorld {
            IntrusivePtr<SceneNode> first = New<SceneNode>();
            IntrusivePtr<SceneNode> second = New<SceneNode>();
            IntrusivePtr<LinkProbeComponent> probe = New<LinkProbeComponent>();
            IntrusivePtr<LinkOtherComponent> other = New<LinkOtherComponent>();

            void Name(LinkReader& reader) const {
                reader.nodes["first"] = first.Get();
                reader.nodes["second"] = second.Get();
                reader.components["probe"] = probe.Get();
                reader.components["other"] = other.Get();
            }
        };

        template <typename T>
        TypedRef Ref(T& object) {
            const TypedRef ref = TypedRef::Of(object);
            EXPECT_TRUE(ref);
            return ref;
        }

        /// Calls @p method with the arguments of the attributes and children of the element @p args
        std::expected<void, CallError> Call(LinkTool& tool, StringView method, XmlDeserializer& reader, StringView args, ISerializer& result) {
            EXPECT_TRUE(reader.LoadFromString("<root>{}</root>"_format(args)));
            EXPECT_TRUE(reader.BeginObject("args"));
            return CallMethod(Ref(tool), method, reader, result);
        }

        const MethodDesc& Method(StringView name) {
            const TypeInfo& info = Require(TypeRegistry::GetInstance().Find("LinkTool"));
            for (const MethodDesc& method : info.methods) {
                if (method.name == name) {
                    return method;
                }
            }
            ADD_FAILURE() << "no method " << String(name).c_str();
            return At(info.methods, 0);
        }

    }  // namespace

    TEST(MethodLinkTest, SignaturesWithLinksAreCallableAndSayWhatTheyLinkTo) {
        for (const StringView name : {"Echo", "Look", "Probe", "Any", "Maybe", "Many", "Hold"}) {
            EXPECT_TRUE(Method(name).callable) << String(name).c_str();
            EXPECT_NE(Method(name).invokeValues, nullptr) << String(name).c_str();
        }

        const TypeDesc& probe = *At(Method("Probe").params, 0).type;
        EXPECT_EQ(probe.kind, TypeKind::Component);
        EXPECT_EQ(probe.ObjectName(), "LinkProbeComponent");
        EXPECT_FALSE(probe.constPointee);
        EXPECT_EQ(Method("Any").result->ObjectName(), "IComponent");
        EXPECT_TRUE(Method("Look").result->constPointee);
        EXPECT_FALSE(SameType(*Method("Look").result, *Method("Echo").result));
        EXPECT_EQ(At(Method("Many").params, 0).type->element->kind, TypeKind::Node);

        EXPECT_FALSE(MethodInterns(Method("Probe"))) << "a link holds none of the fields of its component";
    }

    TEST(MethodLinkTest, ContentHoldsNoLink) {
        const LinkWorld world;
        LinkHolder holder;
        holder.node = world.first.Get();
        holder.component = world.probe.Get();
        holder.probe = world.probe.Get();
        holder.count = 3;

        XmlSerializer writer;
        ASSERT_TRUE(writer.BeginObject("holder"));
        holder.Serialize(writer);
        writer.EndObject();
        const String text = writer.SaveToString();
        EXPECT_TRUE(Contains(text, "count=\"3\"")) << text.c_str();
        for (const StringView key : {"node=", "component=", "probe="}) {
            EXPECT_FALSE(Contains(text, key)) << text.c_str();
        }

        XmlDeserializer reader;
        reader.SetDiagnostics(DiagnosticsMode::Warn);
        ASSERT_TRUE(reader.LoadFromString(R"(<root><holder count="5" node="first"/></root>)"));
        ASSERT_TRUE(reader.BeginObject("holder"));
        LinkHolder loaded;
        loaded.Deserialize(reader);
        reader.EndObject();
        reader.FinishLoad();
        EXPECT_EQ(loaded.node, nullptr);
        EXPECT_EQ(loaded.count, 5);
        ASSERT_EQ(reader.GetWarnings().size(), 1U);
        EXPECT_TRUE(Contains(At(reader.GetWarnings(), 0).errorMessage, "node"));
    }

    TEST(MethodLinkTest, AListOfLinksWritesNoElementForANullOne) {
        const LinkWorld world;
        const Vector<SceneNode*> nodes = {world.first.Get(), nullptr, world.second.Get()};

        LinkRecorder writer;
        Ser::Save(writer, nodes, "nodes");

        const Vector<WrittenLink> expected = {{"value", world.first.Get()}, {"value", world.second.Get()}};
        EXPECT_EQ(writer.links, expected);
    }

    TEST(MethodLinkTest, ArgumentsAndResultsCrossTheHooksAlsoInsideAStructAndAList) {
        const LinkWorld world;
        LinkTool tool;
        LinkReader reader;
        world.Name(reader);
        LinkRecorder writer;

        const auto ran =
            Call(tool, "Hold", reader, R"(<args><holder count="2" node="first" component="other" probe="probe"><nodes><item value="second"/><item value="first"/></nodes></holder></args>)", writer);

        ASSERT_TRUE(ran.has_value()) << ran.error().message.c_str();
        const Vector<WrittenLink> expected = {{"node", world.first.Get()}, {"component", world.other.Get()}, {"value", world.second.Get()}, {"value", world.first.Get()}, {"probe", world.probe.Get()}};
        EXPECT_EQ(writer.links, expected);
        EXPECT_EQ(tool.calls, 1);
    }

    TEST(MethodLinkTest, AnOutListOfLinksIsTheResult) {
        const LinkWorld world;
        LinkTool tool;
        LinkReader reader;
        world.Name(reader);
        LinkRecorder writer;

        const auto ran = Call(tool, "Twice", reader, R"(<args node="second"/>)", writer);

        ASSERT_TRUE(ran.has_value()) << ran.error().message.c_str();
        const Vector<WrittenLink> expected = {{"value", world.second.Get()}, {"value", world.second.Get()}};
        EXPECT_EQ(writer.links, expected);
    }

    TEST(MethodLinkTest, AComponentOfAnotherClassIsRefusedAndTheMethodDoesNotRun) {
        const LinkWorld world;
        LinkTool tool;
        LinkReader reader;
        world.Name(reader);
        LinkRecorder writer;

        const auto ran = Call(tool, "Probe", reader, R"(<args probe="other"/>)", writer);

        ASSERT_FALSE(ran.has_value());
        EXPECT_EQ(ran.error().status, CallStatus::bad_arguments);
        EXPECT_TRUE(Contains(ran.error().message, "LinkOtherComponent")) << ran.error().message.c_str();
        EXPECT_EQ(tool.calls, 0);
    }

    TEST(MethodLinkTest, AReaderThatCarriesNoLinkCannotGiveOneButAnOptionalOneMayBeLeftOut) {
        LinkTool tool;
        LinkRecorder writer;

        for (const StringView method : {"Echo", "Maybe"}) {
            XmlDeserializer reader;
            const auto ran = Call(tool, method, reader, R"(<args node="first"/>)", writer);
            ASSERT_FALSE(ran.has_value()) << String(method).c_str();
            EXPECT_EQ(ran.error().status, CallStatus::bad_arguments);
        }
        EXPECT_EQ(tool.calls, 0);

        XmlDeserializer reader;
        const auto ran = Call(tool, "Maybe", reader, "<args/>", writer);
        ASSERT_TRUE(ran.has_value()) << ran.error().message.c_str();
        EXPECT_EQ(tool.calls, 1);
    }

    TEST(MethodLinkTest, TheSchemaNamesTheTwoKindsAndTheClassOfAComponent) {
        const auto node = MakeTypeSchemaDesc(DescribeType<SceneNode*>());
        EXPECT_EQ(node->kind.View(), "node");
        EXPECT_FALSE(node->object.has_value());

        const auto component = MakeTypeSchemaDesc(DescribeType<const LinkProbeComponent*>());
        EXPECT_EQ(component->kind.View(), "component");
        ASSERT_TRUE(component->object.has_value());
        EXPECT_EQ(component->object->View(), "LinkProbeComponent");

        // What the script stubs are written by: what may not be given to a script, and a number that is a node to it
        EXPECT_FALSE(node->constPointee.has_value());
        EXPECT_TRUE(component->constPointee.value_or(false));
        const auto id = MakeTypeSchemaDesc(DescribeType<NodeId>());
        ASSERT_TRUE(id->object.has_value());
        EXPECT_EQ(id->object->View(), "NodeId");
    }

}  // namespace BECore::Tests
