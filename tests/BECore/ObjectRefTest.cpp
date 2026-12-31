// Reference field types (Reflection/ObjectRef.h) as reflected values: the file forms, the descriptor, access by path and what a property visitor is told.

#include "ObjectRefTest.h"

#include <BECore/Control/JsonDeserializer.h>
#include <BECore/Control/JsonWriter.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Text/Font.h>
#include <BECore/Widgets/PanelAssets/SingleFieldVisitor.h>
#include <Common/SerializedText.h>
#include <Generated/ObjectRefTest.gen.hpp>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ObjectRefData;

    // A reference that holds no asset costs its text alone, on every compiler, and a reader by offset finds the text at the address of the reference
    static_assert(sizeof(NodeRef) == sizeof(PoolString));
    static_assert(sizeof(ComponentRef<OrTarget>) == sizeof(PoolString));
    static_assert(sizeof(SoftAssetRef<Font>) == sizeof(PoolString));
    static_assert(std::is_standard_layout_v<NodeRef>);
    static_assert(std::is_standard_layout_v<AssetRef<ITexture>>);

    namespace {

        OrHolder MakeHolder() {
            OrHolder holder;
            holder.node.SetText("aa"_intern);
            holder.softNode.SetText("aa/bb"_intern);
            holder.component.SetText("cc"_intern);
            holder.softComponent.SetText("dd"_intern);
            holder.texture.SetText("textures/or.png"_intern);
            holder.font.SetText("fonts/or.ttf"_intern);
            holder.nodes = {NodeRef("e1"_intern), NodeRef(), NodeRef("e3"_intern)};
            holder.maybe = ComponentRef<OrTarget>("ff"_intern);
            holder.named["first"] = SoftNodeRef("g1"_intern);
            return holder;
        }

        void ExpectSame(const OrHolder& actual, const OrHolder& expected) {
            EXPECT_EQ(actual.node, expected.node);
            EXPECT_EQ(actual.softNode, expected.softNode);
            EXPECT_EQ(actual.component, expected.component);
            EXPECT_EQ(actual.softComponent, expected.softComponent);
            EXPECT_EQ(actual.texture, expected.texture);
            EXPECT_EQ(actual.font, expected.font);
            EXPECT_EQ(actual.nodes, expected.nodes);
            EXPECT_EQ(actual.maybe, expected.maybe);
            EXPECT_EQ(actual.named, expected.named);
        }

        String XmlOf(const OrHolder& holder) {
            XmlSerializer serializer;
            EXPECT_TRUE(serializer.BeginObject("holder"));
            holder.Serialize(serializer);
            serializer.EndObject();
            return serializer.SaveToString();
        }

        /// Records every reference it is offered and, when told to, writes another text over it
        class ReferenceRecorder final : public IPropertyVisitor {
        public:
            struct Seen {
                String name;
                ReferenceInfo info;
                PoolString text;
            };

            bool VisitReference(StringView name, const ReferenceInfo& info, PoolString& text) override {
                seen.push_back({String(name), info, text});
                if (replacement.Empty()) {
                    return false;
                }
                text = replacement;
                return true;
            }

            bool Visit(StringView /*name*/, bool& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int8_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint8_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int16_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint16_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int32_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint32_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, int64_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, uint64_t& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, float& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, double& /*value*/) override {
                return false;
            }
            bool Visit(StringView /*name*/, PoolString& /*value*/) override {
                ++plainTexts;
                return false;
            }
            bool Visit(StringView /*name*/, String& /*value*/) override {
                return false;
            }

            const Seen* Find(StringView name) const {
                for (const Seen& entry : seen) {
                    if (entry.name == name) {
                        return &entry;
                    }
                }
                return nullptr;
            }

            Vector<Seen> seen;
            PoolString replacement;
            int plainTexts = 0;
        };

    }  // namespace

    TEST(ObjectRefTest, AReferenceIsOneAttributeInXml) {
        const OrHolder holder = MakeHolder();
        const String text = XmlOf(holder);
        EXPECT_NE(text.find("node=\"aa\""), String::npos) << text.c_str();
        EXPECT_NE(text.find("softNode=\"aa/bb\""), String::npos) << text.c_str();
        EXPECT_NE(text.find("maybe=\"ff\""), String::npos) << text.c_str();
        EXPECT_NE(text.find("value=\"e1\""), String::npos) << text.c_str();

        XmlDeserializer reader;
        ASSERT_TRUE(reader.LoadFromString(text));
        ASSERT_TRUE(reader.BeginObject("holder"));
        OrHolder loaded;
        loaded.Deserialize(reader);
        reader.EndObject();
        EXPECT_FALSE(reader.HasErrors());
        ExpectSame(loaded, holder);
    }

    TEST(ObjectRefTest, EveryReferenceSurvivesBinary) {
        const OrHolder holder = MakeHolder();
        BinarySerializer writer;
        ASSERT_TRUE(writer.BeginObject("holder"));
        holder.Serialize(writer);
        writer.EndObject();

        BinaryDeserializer reader;
        ASSERT_TRUE(reader.LoadFromBuffer(writer.GetData()));
        ASSERT_TRUE(reader.BeginObject("holder"));
        OrHolder loaded;
        loaded.Deserialize(reader);
        reader.EndObject();
        EXPECT_FALSE(reader.HasErrors());
        ExpectSame(loaded, holder);
    }

    TEST(ObjectRefTest, EveryReferenceSurvivesJsonAndTheStreamingWriterAgrees) {
        const OrHolder holder = MakeHolder();
        const String document = SerializedText(holder);

        JsonDeserializer reader;
        ASSERT_TRUE(reader.Load(document));
        OrHolder loaded;
        loaded.Deserialize(reader);
        EXPECT_FALSE(reader.HasErrors());
        ExpectSame(loaded, holder);

        String streamed;
        JsonWriter writer(streamed);
        holder.WriteJson(writer);
        JsonDeserializer streamedReader;
        ASSERT_TRUE(streamedReader.Load(streamed)) << streamed.c_str();
        OrHolder fromStream;
        fromStream.Deserialize(streamedReader);
        EXPECT_FALSE(streamedReader.HasErrors()) << streamed.c_str();
        ExpectSame(fromStream, holder);
    }

    TEST(ObjectRefTest, TheDescriptorSaysWhatAReferenceRefersTo) {
        const TypeDesc& component = DescribeType<ComponentRef<OrTarget>>();
        EXPECT_EQ(component.kind, TypeKind::String);
        EXPECT_TRUE(component.interns);
        EXPECT_EQ(component.referenceTarget, ReferenceTarget::Component);
        EXPECT_FALSE(component.softReference);
        EXPECT_EQ(component.ObjectName(), "OrTarget");

        EXPECT_EQ(DescribeType<NodeRef>().referenceTarget, ReferenceTarget::Node);
        EXPECT_TRUE(DescribeType<NodeRef>().ObjectName().empty());
        EXPECT_TRUE(DescribeType<SoftAssetRef<Font>>().softReference);
        EXPECT_EQ(DescribeType<AssetRef<ITexture>>().referenceTarget, ReferenceTarget::Asset);
        EXPECT_EQ(DescribeType<AssetRef<ITexture>>().ObjectName(), "ITexture");
        EXPECT_EQ(DescribeType<Vector<NodeRef>>().element->referenceTarget, ReferenceTarget::Node);

        EXPECT_FALSE(SameType(DescribeType<NodeRef>(), DescribeType<PoolString>()));
        EXPECT_FALSE(SameType(DescribeType<NodeRef>(), DescribeType<SoftNodeRef>()));
        EXPECT_FALSE(SameType(component, DescribeType<NodeRef>()));
        EXPECT_FALSE(SameType(DescribeType<AssetRef<ITexture>>(), DescribeType<AssetRef<Font>>()));
        EXPECT_TRUE(SameType(component, DescribeType<ComponentRef<OrTarget>>()));
    }

    TEST(ObjectRefTest, APathReadsAndWritesTheText) {
        OrHolder holder = MakeHolder();
        const TypedRef ref = TypedRef::Of(holder);
        ASSERT_TRUE(ref);

        const auto read = GetProperty(ref, "nodes[2]");
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(*read, PropertyValue(String("e3")));

        const auto refused = SetProperty(ref, "component", PropertyValue(String("or_path_target")));
        ASSERT_FALSE(refused.has_value());
        EXPECT_EQ(refused.error().code, PropertyErrorCode::interning);

        SetOptions options;
        options.allowInterning = true;
        ASSERT_TRUE(SetProperty(ref, "component", PropertyValue(String("or_path_target")), options).has_value());
        EXPECT_EQ(holder.component.GetText(), "or_path_target"_intern);
    }

    TEST(ObjectRefTest, AVisitorIsToldTheKindOfEveryReference) {
        OrHolder holder = MakeHolder();
        ReferenceRecorder recorder;
        EXPECT_FALSE(holder.AcceptPropertyVisitor(recorder));
        EXPECT_EQ(recorder.plainTexts, 0);

        const ReferenceRecorder::Seen* softComponent = recorder.Find("softComponent");
        ASSERT_NE(softComponent, nullptr);
        EXPECT_EQ(softComponent->info.target, ReferenceTarget::Component);
        EXPECT_TRUE(softComponent->info.soft);
        EXPECT_EQ(softComponent->info.typeName, "OrTarget");
        EXPECT_EQ(softComponent->info.assetKind, AssetKind::None);
        EXPECT_EQ(softComponent->text, "dd"_intern);

        const ReferenceRecorder::Seen* texture = recorder.Find("texture");
        ASSERT_NE(texture, nullptr);
        EXPECT_EQ(texture->info.target, ReferenceTarget::Asset);
        EXPECT_EQ(texture->info.assetKind, AssetKind::Texture);
        ASSERT_NE(recorder.Find("font"), nullptr);
        EXPECT_EQ(recorder.Find("font")->info.assetKind, AssetKind::Font);

        // An element of a list, the value of a map and of an engaged optional
        ASSERT_NE(recorder.Find("[2]"), nullptr);
        EXPECT_EQ(recorder.Find("[2]")->info.target, ReferenceTarget::Node);
        ASSERT_NE(recorder.Find("first"), nullptr);
        EXPECT_TRUE(recorder.Find("first")->info.soft);
        ASSERT_NE(recorder.Find("maybe"), nullptr);
        EXPECT_EQ(recorder.Find("maybe")->info.target, ReferenceTarget::Component);
    }

    TEST(ObjectRefTest, AVisitorWritesAReferenceThroughItsText) {
        OrHolder holder = MakeHolder();
        ReferenceRecorder recorder;
        recorder.replacement = "rewritten"_intern;
        EXPECT_TRUE(holder.AcceptPropertyVisitor(recorder));
        EXPECT_EQ(holder.node.GetText(), "rewritten"_intern);
        EXPECT_EQ(holder.nodes[1].GetText(), "rewritten"_intern);
        EXPECT_EQ(holder.named["first"].GetText(), "rewritten"_intern);
    }

    TEST(ObjectRefTest, AVisitorOfOneFieldStillHearsThatItIsAReference) {
        OrHolder holder = MakeHolder();
        ReferenceRecorder recorder;
        recorder.replacement = "rewritten"_intern;
        SingleFieldVisitor one(recorder, "component");
        EXPECT_TRUE(holder.AcceptPropertyVisitor(one));

        ASSERT_EQ(recorder.seen.size(), 1u);
        EXPECT_EQ(recorder.seen.front().info.target, ReferenceTarget::Component);
        EXPECT_EQ(recorder.plainTexts, 0);
        EXPECT_EQ(holder.component.GetText(), "rewritten"_intern);
        EXPECT_EQ(holder.node.GetText(), "aa"_intern);
    }

}  // namespace BECore::Tests
