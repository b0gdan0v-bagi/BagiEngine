#include "SchemaExportTest.h"

#include <BECore/Control/ControlRoots.h>
#include <BECore/Control/JsonView.h>
#include <BECore/Control/SchemaExport.h>
#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/ObjectRef.h>
#include <BECore/Reflection/TypeRegistry.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/SchemaExportReference.h>
#include <BECore/UI/UIBoxStyle.h>
#include <BECore/UI/UIElementStyle.h>
#include <BECore/UI/UITextEffects.h>
#include <BECore/Widgets/IWidget.h>
#include <Common/ControlTestSupport.h>
#include <Common/JsonDoc.h>
#include <Common/Require.h>
#include <Common/ScratchScopeFixture.h>
#include <Generated/SchemaExportTest.gen.hpp>
#include <gtest/gtest.h>

// The byte, reference, order and size cases pin the deprecated builders until they are removed
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

namespace BECore::SchemaTestData {

    bool SchemaMethods::Initialize(IDeserializer& /*deserializer*/) {
        return true;
    }

    SchemaNode* SchemaMethods::Find(int32_t /*id*/) const {
        return nullptr;
    }

}  // namespace BECore::SchemaTestData

namespace BECore::Tests {

    using namespace SchemaTestData;

    namespace {

        template <typename T, typename Parent = void, typename FactoryBase = void>
        void Add(TypeRegistry& registry) {
            registry.Register(MakeTypeInfo<T, Parent, FactoryBase>());
        }

        /// Every test type, registered in the order the caller wants (@p reversed flips it)
        void Fill(TypeRegistry& registry, bool reversed) {
            using Step = void (*)(TypeRegistry&);
            const Step steps[] = {
                &Add<SchemaLeaf>,
                &Add<SchemaNode>,
                &Add<SchemaShape>,
                &Add<SchemaCircle, SchemaShape, SchemaShape>,
                &Add<SchemaDisc, SchemaCircle, SchemaShape>,
                &Add<SchemaSquare, SchemaShape, SchemaShape>,
                &Add<SchemaAllShapes>,
                &Add<SchemaAttributed>,
                &Add<SchemaNested>,
                &Add<SchemaValueFields>,
                &Add<SchemaMethods>,
                &Add<SchemaOpenEvent>,
                &Add<SchemaClosedEvent>,
                &Add<SchemaTaggedEvent>,
                &Add<SchemaDataEvent>,
                &Add<SchemaGadget>,
                &Add<SchemaGizmo, SchemaGadget>,
            };
            const size_t count = sizeof(steps) / sizeof(steps[0]);
            for (size_t i = 0; i < count; ++i) {
                steps[reversed ? count - 1 - i : i](registry);
            }
        }

        /// The names of the attributes `Serialize` of @p value writes, sorted
        template <typename T>
        Vector<String> WrittenAttributes(const T& value) {
            XmlSerializer serializer;
            value.Serialize(serializer);
            Vector<String> names;
            for (const pugi::xml_attribute attribute : serializer.GetRootNode().attributes()) {
                names.emplace_back(attribute.name());
            }
            eastl::sort(names.begin(), names.end());
            return names;
        }

        /// The `flatMembers` of the desc of @p T as the schema writes them, sorted
        template <typename T>
        Vector<String> FlatMembersOf() {
            const IntrusivePtr<TypeSchemaDesc> schema = MakeTypeSchemaDesc(DescribeType<T>());
            Vector<String> names;
            if (schema->flatMembers) {
                for (const TextView name : *schema->flatMembers) {
                    names.emplace_back(name.View());
                }
            }
            eastl::sort(names.begin(), names.end());
            return names;
        }

        /// The member @p key of @p object, which has to be there
        JsonView Member(JsonView object, StringView key) {
            const Optional<JsonView> found = object.Find(key);
            EXPECT_TRUE(found.has_value()) << String(key).c_str();
            return found ? *found : JsonView();
        }

        /// The text of an answer with its own tape: the views of it live as long as the object
        template <typename T>
        JsonDoc DocOf(const T& answer) {
            const String text = WrittenText(answer);
            return JsonDoc(StringView(text.c_str(), text.size()));
        }

        /// The entry of the named type in a schema or a `list_types` array; not valid when there is none
        JsonView EntryNamed(JsonView list, StringView name) {
            for (const JsonView entry : list.Items()) {
                if (StringOf(entry, "name") == String(name)) {
                    return entry;
                }
            }
            return JsonView();
        }

        JsonView FieldNamed(JsonView entry, StringView name) {
            const JsonView found = EntryNamed(MemberOf(entry, "fields"), name);
            EXPECT_TRUE(found.IsValid()) << String(name).c_str();
            return found;
        }

        /// Whether an object anywhere in @p json has a member of this name
        bool HasKeyNamed(JsonView json, StringView key) {
            if (json.IsObject()) {
                if (json.Find(key).has_value()) {
                    return true;
                }
                for (const JsonMember member : json.Members()) {
                    if (HasKeyNamed(member.value, key)) {
                        return true;
                    }
                }
            } else if (json.IsArray()) {
                for (const JsonView element : json.Items()) {
                    if (HasKeyNamed(element, key)) {
                        return true;
                    }
                }
            }
            return false;
        }

        String KindOf(JsonView type) {
            return StringOf(type, "kind");
        }

        JsonView TypeOfField(JsonView entry, StringView field) {
            return MemberOf(FieldNamed(entry, field), "type");
        }

        /// TypeOfField() over the `allFields` of a `describe_type` answer
        JsonView TypeOfChainField(JsonView described, StringView field) {
            const JsonView found = EntryNamed(MemberOf(described, "allFields"), field);
            EXPECT_TRUE(found.IsValid()) << String(field).c_str();
            return MemberOf(found, "type");
        }

        void ExpectEmptyArray(JsonView array) {
            EXPECT_TRUE(array.IsArray() && array.Size() == 0U);
        }

        /// The names of the entries of a `list_types` answer
        Vector<String> NamesOf(JsonView answer) {
            Vector<String> result;
            for (const JsonView entry : MemberOf(answer, "types").Items()) {
                result.push_back(StringOf(entry, "name"));
            }
            return result;
        }

        class SchemaExportTest : public ScratchScopeFixture {
        protected:
            void SetUp() override {
                Fill(registry, false);
                schemaDoc = MakeUnique<JsonDoc>(StringView(WrittenText(MakeSchemaAnswer(registry, roots))));
                schema = schemaDoc->Root();
            }

            JsonView Types() const {
                return MemberOf(schema, "types");
            }

            JsonView Entry(StringView name) const {
                const JsonView entry = EntryNamed(Types(), name);
                EXPECT_TRUE(entry.IsValid()) << String(name).c_str();
                return entry;
            }

            const TypeInfo& Info(StringView name) const {
                const TypeInfo* info = registry.Find(name);
                EXPECT_NE(info, nullptr) << String(name).c_str();
                return info != nullptr ? *info : MakeTypeInfo<SchemaLeaf>();
            }

            TypeRegistry registry;
            ControlRoots roots;
            UniquePtr<JsonDoc> schemaDoc;
            JsonView schema;
        };

        // The builders return answer structs on the thread's scratch arena: a case holds them inside the scope of its fixture.
        using SchemaExportPayloadTest = ScratchScopeFixture;
        using SchemaExportReferenceTest = ScratchScopeFixture;
        using SchemaExportOrderTest = ScratchScopeFixture;
        using SchemaExportEmptyTest = ScratchScopeFixture;
        using SchemaExportEngineTest = ScratchScopeFixture;

    }  // namespace

    TEST_F(SchemaExportTest, TheDocumentHasTheFourParts) {
        EXPECT_EQ(IntOf(schema, "version"), kSchemaVersion);
        EXPECT_TRUE(Member(schema, "types").IsArray());
        EXPECT_TRUE(Member(schema, "factories").IsArray());
        EXPECT_TRUE(Member(schema, "roots").IsArray());
        EXPECT_EQ(Types().Size(), registry.All().size());
    }

    TEST_F(SchemaExportTest, TypesAreSortedByName) {
        ASSERT_GT(Types().Size(), 0u);
        String previous;
        for (const JsonView entry : Types().Items()) {
            const String name = StringOf(entry, "name");
            EXPECT_LT(previous, name);
            previous = name;
        }
    }

    TEST_F(SchemaExportTest, EveryShapeOfAFieldIsDescribed) {
        const JsonView all = Entry("SchemaAllShapes");
        EXPECT_EQ(KindOf(TypeOfField(all, "flag")), "bool");
        EXPECT_EQ(KindOf(TypeOfField(all, "count")), "int32");
        EXPECT_EQ(KindOf(TypeOfField(all, "big")), "uint64");
        EXPECT_EQ(KindOf(TypeOfField(all, "precise")), "double");
        EXPECT_EQ(KindOf(TypeOfField(all, "text")), "string");
        EXPECT_FALSE(MemberOf(TypeOfField(all, "text"), "capacity").IsValid()) << "a String has no limit";
        EXPECT_EQ(KindOf(TypeOfField(all, "fixedText")), "string");
        EXPECT_EQ(IntOf(TypeOfField(all, "fixedText"), "capacity"), 8);
        EXPECT_EQ(KindOf(TypeOfField(all, "name")), "string");

        const JsonView mode = TypeOfField(all, "mode");
        EXPECT_EQ(KindOf(mode), "enum");
        const JsonView values = Member(mode, "values");
        ASSERT_TRUE(values.IsArray());
        ASSERT_EQ(values.Size(), 3U);
        EXPECT_TRUE(ItemAt(values, 0).TextEquals("Off"));
        EXPECT_TRUE(ItemAt(values, 2).TextEquals("Auto"));

        const JsonView leaf = TypeOfField(all, "leaf");
        EXPECT_EQ(KindOf(leaf), "object");
        EXPECT_EQ(StringOf(leaf, "object"), "SchemaLeaf");

        const JsonView node = TypeOfField(all, "node");
        EXPECT_EQ(KindOf(node), "pointer");
        EXPECT_EQ(StringOf(node, "object"), "SchemaNode");

        const JsonView items = TypeOfField(all, "items");
        EXPECT_EQ(KindOf(items), "list");
        EXPECT_EQ(BoolOf(items, "resizable"), true);
        EXPECT_EQ(KindOf(Member(items, "element")), "int32");

        const JsonView fixedItems = TypeOfField(all, "fixedItems");
        EXPECT_EQ(BoolOf(fixedItems, "resizable"), true) << "a fixed vector holds a changing number of elements, at most its capacity";
        EXPECT_EQ(IntOf(fixedItems, "capacity"), 3);

        const JsonView ordered = TypeOfField(all, "ordered");
        EXPECT_EQ(KindOf(ordered), "map");
        EXPECT_EQ(KindOf(Member(ordered, "key")), "int32");
        EXPECT_EQ(KindOf(Member(ordered, "element")), "string");

        const JsonView maybe = TypeOfField(all, "maybe");
        EXPECT_EQ(KindOf(maybe), "optional");
        EXPECT_EQ(KindOf(Member(maybe, "element")), "int32");

        const JsonView entry = TypeOfField(all, "entry");
        EXPECT_EQ(KindOf(entry), "pair");
        EXPECT_EQ(KindOf(Member(entry, "key")), "int32");
        EXPECT_EQ(KindOf(Member(entry, "element")), "string");

        const JsonView choice = TypeOfField(all, "choice");
        EXPECT_EQ(KindOf(choice), "variant");
        const JsonView alternatives = Member(choice, "alternatives");
        ASSERT_TRUE(alternatives.IsArray());
        ASSERT_EQ(alternatives.Size(), 2U);
        EXPECT_EQ(KindOf(ItemAt(alternatives, 0)), "int32");
        EXPECT_EQ(KindOf(ItemAt(alternatives, 1)), "string");

        const JsonView leaves = TypeOfField(all, "leaves");
        EXPECT_EQ(StringOf(Member(leaves, "element"), "object"), "SchemaLeaf");

        const JsonView shapes = TypeOfField(all, "shapes");
        EXPECT_EQ(KindOf(Member(shapes, "element")), "pointer");
        EXPECT_EQ(StringOf(Member(shapes, "element"), "object"), "SchemaShape");
    }

    TEST_F(SchemaExportPayloadTest, AJsonPayloadFieldIsAny) {
        TypeRegistry local;
        Add<SchemaPayloadFields>(local);
        const TypeInfo& info = Require(local.Find("SchemaPayloadFields"));

        const JsonDoc described = DocOf(DescribeTypeBrief(info, local, {}));
        const JsonView body = TypeOfChainField(described, "body");
        EXPECT_EQ(KindOf(body), "any");
        EXPECT_EQ(String(body.Raw()), R"({"kind":"any"})");

        const JsonView maybeBody = TypeOfChainField(described, "maybeBody");
        EXPECT_EQ(KindOf(maybeBody), "optional");
        EXPECT_EQ(KindOf(Member(maybeBody, "element")), "any");

        EXPECT_EQ(KindOf(TypeOfChainField(described, "position")), "opaque") << "another opaque type is still told as such";

        ControlRoots roots;
        const JsonDoc schema = DocOf(MakeSchemaAnswer(local, roots));
        const JsonView entry = EntryNamed(Member(schema, "types"), "SchemaPayloadFields");
        ASSERT_TRUE(entry.IsValid());
        EXPECT_EQ(KindOf(TypeOfField(entry, "body")), "any");
    }

    TEST_F(SchemaExportTest, AValueFieldIsDescribedAsSuchWithItsType) {
        const JsonView fields = Entry("SchemaValueFields");

        const JsonView damage = TypeOfField(fields, "damage");
        EXPECT_EQ(KindOf(damage), "value");
        EXPECT_EQ(KindOf(Member(damage, "element")), "int32");
        EXPECT_EQ(KindOf(Member(TypeOfField(fields, "alive"), "element")), "bool");
        const JsonView position = TypeOfField(fields, "position");
        EXPECT_EQ(KindOf(position), "value");
        EXPECT_EQ(KindOf(Member(position, "element")), "opaque");

        const JsonView attributes = MemberOf(FieldNamed(fields, "percent"), "attributes");
        ASSERT_TRUE(attributes.IsValid());
        const JsonView range = MemberOf(attributes, "range");
        ASSERT_TRUE(range.IsArray());
        EXPECT_EQ(ItemAt(range, 1).AsDouble(), 100.0);
    }

    TEST_F(SchemaExportTest, ATypeThatIsOneAttributeTextSaysSo) {
        for (const TypeDesc* desc : {&DescribeType<UIColor>(), &DescribeType<UIEdges>()}) {
            const JsonDoc type = DocOf(*MakeTypeSchemaDesc(*desc));
            EXPECT_EQ(String(Member(type, "attributeText").Raw()), "true");
            EXPECT_FALSE(type.Root().Find("flatMembers").has_value());
        }
        EXPECT_FALSE(DocOf(*MakeTypeSchemaDesc(DescribeType<Color>())).Root().Find("attributeText").has_value()) << "a plain colour is an element";
    }

    TEST_F(SchemaExportTest, AFlatTypeNamesTheAttributesItWrites) {
        UIElementStyle style;
        style.visible = false;
        style.rect.anchor = UIAnchor::Center;
        style.rect.anchorMin = Vec2{0.1f, 0.1f};
        style.rect.anchorMax = Vec2{0.9f, 0.9f};
        style.rect.pivot = Vec2{0.5f, 0.5f};
        style.rect.x = style.rect.y = style.rect.width = style.rect.height = UILength::Px(1.0f);
        style.rect.minWidth = style.rect.maxWidth = style.rect.minHeight = style.rect.maxHeight = UILength::Px(2.0f);
        style.rect.aspectRatio = 2.0f;
        style.rect.aspectMode = UIAspectMode::Fill;
        style.rect.margin.left = 1.0f;
        style.rect.flex = 1.0f;
        style.rect.region = "safe"_intern;
        style.stack.direction = UIStackDirection::Horizontal;
        style.stack.spacing = 1.0f;
        style.stack.padding.left = 1.0f;
        style.stack.wrap = true;
        style.stack.crossAlign = UIStackAlign::End;
        style.fontSize = 12.0f;
        EXPECT_EQ(FlatMembersOf<UIElementStyle>(), WrittenAttributes(style));

        UIBoxStyle box;
        box.cornerRadius = UICorners::Uniform(1.0f);
        box.borderWidth = 1.0f;
        box.borderColor = box.gradientColor = box.highlight = UIColor(1, 2, 3, 4);
        box.gradientDirection = UIGradientDirection::Vertical;
        box.shadow.blur = box.glow.blur = 1.0f;
        EXPECT_EQ(FlatMembersOf<UIBoxStyle>(), WrittenAttributes(box));

        UITextEffects effects;
        effects.outlineWidth = 1.0f;
        effects.shadowOffsetX = 1.0f;
        EXPECT_EQ(FlatMembersOf<UITextEffects>(), WrittenAttributes(effects));
    }

    TEST_F(SchemaExportTest, AMathTypeIsNamedInItsOpaqueDesc) {
        const Pair<const TypeDesc*, StringView> cases[] = {
            {&DescribeType<Vec2>(), "Vec2"},   {&DescribeType<Vec3>(), "Vec3"},   {&DescribeType<Vec4>(), "Vec4"},   {&DescribeType<IVec2>(), "IVec2"},
            {&DescribeType<Quat>(), "Quat"},   {&DescribeType<Rect>(), "Rect"},   {&DescribeType<Color>(), "Color"}, {&DescribeType<Vec2d>(), "Vec2d"},
            {&DescribeType<Vec3d>(), "Vec3d"}, {&DescribeType<Vec4d>(), "Vec4d"}, {&DescribeType<Quatd>(), "Quatd"}, {&DescribeType<Mat4d>(), "Mat4d"},
        };
        for (const auto& [desc, name] : cases) {
            const JsonDoc type = DocOf(*MakeTypeSchemaDesc(*desc));
            EXPECT_EQ(KindOf(type), "opaque");
            EXPECT_EQ(StringOf(type, "object"), String(name));
        }

        const JsonDoc rect = DocOf(*MakeTypeSchemaDesc(DescribeType<Rect>()));
        EXPECT_EQ(String(Member(rect, "members").Raw()), R"(["x","y","w","h"])");
        const JsonDoc matrix = DocOf(*MakeTypeSchemaDesc(DescribeType<Mat4d>()));
        EXPECT_FALSE(matrix.Root().Find("members").has_value()) << "a matrix is no math value by name";

        const JsonDoc list = DocOf(*MakeTypeSchemaDesc(DescribeType<Vector<Color>>()));
        EXPECT_EQ(StringOf(Member(list, "element"), "object"), "Color");

        const JsonDoc doubles = DocOf(*MakeTypeSchemaDesc(DescribeType<Vector<Vec3d>>()));
        EXPECT_EQ(StringOf(Member(doubles, "element"), "object"), "Vec3d");
    }

    TEST_F(SchemaExportPayloadTest, AReferenceIsAStringThatSaysWhatItNames) {
        const JsonDoc node = DocOf(*MakeTypeSchemaDesc(DescribeType<NodeRef>()));
        EXPECT_EQ(String(node.Root().Raw()), R"({"kind":"string","reference":"node","soft":false})");

        const JsonDoc component = DocOf(*MakeTypeSchemaDesc(DescribeType<SoftComponentRef<TransformComponent>>()));
        EXPECT_EQ(String(component.Root().Raw()), R"({"kind":"string","object":"TransformComponent","reference":"component","soft":true})");

        const JsonDoc assets = DocOf(*MakeTypeSchemaDesc(DescribeType<Vector<AssetRef<ITexture>>>()));
        const JsonView element = Member(assets, "element");
        EXPECT_EQ(StringOf(element, "reference"), "asset");
        EXPECT_EQ(StringOf(element, "object"), "ITexture");

        EXPECT_FALSE(MemberOf(DocOf(*MakeTypeSchemaDesc(DescribeType<PoolString>())), "reference").IsValid());
    }

    TEST_F(SchemaExportTest, MembersThatDoNotApplyAreAbsent) {
        const JsonView count = TypeOfField(Entry("SchemaAllShapes"), "count");
        EXPECT_FALSE(MemberOf(count, "element").IsValid());
        EXPECT_FALSE(MemberOf(count, "key").IsValid());
        EXPECT_FALSE(MemberOf(count, "values").IsValid());
        EXPECT_FALSE(MemberOf(count, "object").IsValid());
        EXPECT_FALSE(MemberOf(count, "resizable").IsValid());
        EXPECT_FALSE(MemberOf(count, "capacity").IsValid());
    }

    TEST_F(SchemaExportTest, AttributesAppearOnlyWhenSet) {
        const JsonView attributed = Entry("SchemaAttributed");

        const JsonView opacity = MemberOf(FieldNamed(attributed, "opacity"), "attributes");
        ASSERT_TRUE(opacity.IsValid());
        const JsonView range = MemberOf(opacity, "range");
        ASSERT_TRUE(range.IsArray());
        ASSERT_EQ(range.Size(), 2U);
        EXPECT_EQ(ItemAt(range, 0).AsDouble(), 0.0);
        EXPECT_EQ(ItemAt(range, 1).AsDouble(), 1.0);
        EXPECT_EQ(MemberOf(opacity, "step").AsDouble(), 0.05);
        EXPECT_EQ(StringOf(opacity, "tooltip"), "Share of the screen");
        EXPECT_FALSE(MemberOf(opacity, "readonly").IsValid());

        const JsonView flags = MemberOf(FieldNamed(attributed, "flags"), "attributes");
        ASSERT_TRUE(flags.IsValid());
        EXPECT_EQ(BoolOf(flags, "readonly"), true);
        EXPECT_EQ(BoolOf(flags, "hidden"), true);
        EXPECT_EQ(BoolOf(flags, "required"), true);
        EXPECT_FALSE(MemberOf(flags, "range").IsValid());

        const JsonView plain = MemberOf(FieldNamed(attributed, "plain"), "attributes");
        ASSERT_TRUE(plain.IsValid());
        EXPECT_TRUE(plain.IsObject());
        EXPECT_EQ(plain.Size(), 0U);
    }

    TEST_F(SchemaExportTest, MethodsSayWhetherTheyCanBeCalled) {
        const JsonView methods = Member(Entry("SchemaMethods"), "methods");
        ASSERT_TRUE(methods.IsArray());

        const JsonView add = EntryNamed(methods, "Add");
        ASSERT_TRUE(add.IsValid());
        EXPECT_EQ(BoolOf(add, "callable"), true);
        EXPECT_EQ(BoolOf(add, "isConst"), false);
        EXPECT_EQ(KindOf(Member(add, "result")), "int32");
        const JsonView params = Member(add, "params");
        ASSERT_TRUE(params.IsArray());
        ASSERT_EQ(params.Size(), 2U);
        EXPECT_EQ(StringOf(ItemAt(params, 0), "name"), "amount");
        EXPECT_EQ(KindOf(Member(ItemAt(params, 0), "type")), "int32");
        EXPECT_EQ(KindOf(Member(ItemAt(params, 1), "type")), "string");

        const JsonView reset = EntryNamed(methods, "Reset");
        ASSERT_TRUE(reset.IsValid());
        EXPECT_EQ(KindOf(Member(reset, "result")), "void");
        ExpectEmptyArray(Member(reset, "params"));

        const JsonView isEmpty = EntryNamed(methods, "IsEmpty");
        ASSERT_TRUE(isEmpty.IsValid());
        EXPECT_EQ(BoolOf(isEmpty, "isConst"), true);

        const JsonView initialize = EntryNamed(methods, "Initialize");
        ASSERT_TRUE(initialize.IsValid());
        EXPECT_EQ(BoolOf(initialize, "callable"), false) << "an IDeserializer& parameter cannot come from outside";
        EXPECT_EQ(KindOf(Member(ItemAt(Member(initialize, "params"), 0), "type")), "unknown");

        const JsonView find = EntryNamed(methods, "Find");
        ASSERT_TRUE(find.IsValid());
        EXPECT_EQ(BoolOf(find, "callable"), false) << "a pointer result is not written";
    }

    TEST_F(SchemaExportTest, TheParentChainAndTheFlagsOfAType) {
        const JsonView circle = Entry("SchemaCircle");
        EXPECT_EQ(StringOf(circle, "parent"), "SchemaShape");
        EXPECT_EQ(StringOf(circle, "factoryBase"), "SchemaShape");
        EXPECT_EQ(BoolOf(circle, "abstract"), false);
        EXPECT_EQ(BoolOf(circle, "creatable"), true);
        EXPECT_EQ(StringOf(circle, "icon"), "circle");
        EXPECT_EQ(StringOf(circle, "purpose"), "common");
        EXPECT_EQ(StringOf(Entry("SchemaSquare"), "purpose"), "visual");

        const JsonView shape = Entry("SchemaShape");
        EXPECT_FALSE(MemberOf(shape, "parent").IsValid()) << "a type with no parent has no parent key";
        EXPECT_EQ(BoolOf(shape, "abstract"), true);
        EXPECT_EQ(BoolOf(shape, "creatable"), false);
        EXPECT_FALSE(MemberOf(shape, "factoryBase").IsValid());

        const JsonView disc = Entry("SchemaDisc");
        EXPECT_EQ(StringOf(disc, "parent"), "SchemaCircle");
        EXPECT_EQ(Member(disc, "fields").Size(), 1U) << "a type lists its own fields only";
    }

    TEST_F(SchemaExportTest, TheFactoryHierarchyHasTheElementName) {
        const JsonView factories = Member(schema, "factories");
        ASSERT_TRUE(factories.IsArray());
        ASSERT_EQ(factories.Size(), 1U);
        const JsonView factory = ItemAt(factories, 0);
        EXPECT_EQ(StringOf(factory, "base"), "SchemaShape");
        EXPECT_EQ(StringOf(factory, "elementName"), "shape");
        const JsonView derived = Member(factory, "derived");
        ASSERT_TRUE(derived.IsArray());
        ASSERT_EQ(derived.Size(), 3U);
        EXPECT_TRUE(ItemAt(derived, 0).TextEquals("SchemaCircle"));
        EXPECT_TRUE(ItemAt(derived, 1).TextEquals("SchemaDisc"));
        EXPECT_TRUE(ItemAt(derived, 2).TextEquals("SchemaSquare"));
    }

    TEST_F(SchemaExportTest, EventsAreListedByNameWithWhatAClientMayDo) {
        const JsonView events = Member(schema, "events");
        ASSERT_TRUE(events.IsArray());
        // Sorted by name; the data-only event has no channel and is not there
        ASSERT_EQ(events.Size(), 3U);
        const char* const names[] = {"SchemaClosedEvent", "SchemaOpenEvent", "SchemaTaggedEvent"};
        const bool emit[] = {false, true, true};
        const bool interns[] = {false, false, true};
        for (size_t i = 0; i < 3; ++i) {
            const JsonView entry = ItemAt(events, i);
            EXPECT_EQ(StringOf(entry, "name"), names[i]);
            EXPECT_EQ(BoolOf(entry, "emit"), emit[i]) << names[i];
            EXPECT_EQ(BoolOf(entry, "interns"), interns[i]) << names[i];
        }
    }

    TEST_F(SchemaExportTest, RootsAreListedWithTheTypeOfTheirObject) {
        SchemaLeaf leaf;
        roots.Register("zeta", ControlRoot{[&leaf, this] { return TypedRef{&leaf, &Info("SchemaLeaf")}; }});
        roots.Register("alpha", ControlRoot{});

        const JsonDoc built = DocOf(MakeSchemaAnswer(registry, roots));
        const JsonView list = Member(built, "roots");
        ASSERT_TRUE(list.IsArray());
        ASSERT_EQ(list.Size(), 2U);
        EXPECT_EQ(StringOf(ItemAt(list, 0), "name"), "alpha");
        EXPECT_FALSE(MemberOf(ItemAt(list, 0), "type").IsValid()) << "a root with no object has no type";
        EXPECT_EQ(StringOf(ItemAt(list, 1), "name"), "zeta");
        EXPECT_EQ(StringOf(ItemAt(list, 1), "type"), "SchemaLeaf");
    }

    TEST_F(SchemaExportTest, DescribeTypeAddsTheChainsAndTheOwnersOfFields) {
        DescribeTypeSections derived;
        derived.derived = true;
        const JsonDoc described = DocOf(DescribeTypeBrief(Info("SchemaDisc"), registry, derived));
        EXPECT_EQ(StringOf(described, "name"), "SchemaDisc");

        const JsonView bases = Member(described, "bases");
        ASSERT_TRUE(bases.IsArray());
        ASSERT_EQ(bases.Size(), 2U);
        EXPECT_TRUE(ItemAt(bases, 0).TextEquals("SchemaCircle"));
        EXPECT_TRUE(ItemAt(bases, 1).TextEquals("SchemaShape"));
        ExpectEmptyArray(Member(described, "derived"));

        const JsonView allFields = Member(described, "allFields");
        ASSERT_TRUE(allFields.IsArray());
        ASSERT_EQ(allFields.Size(), 2U);
        EXPECT_EQ(StringOf(ItemAt(allFields, 0), "name"), "radius");
        EXPECT_EQ(StringOf(ItemAt(allFields, 0), "owner"), "SchemaCircle");
        EXPECT_EQ(StringOf(ItemAt(allFields, 1), "name"), "filled");
        EXPECT_EQ(StringOf(ItemAt(allFields, 1), "owner"), "SchemaDisc");

        const JsonDoc shape = DocOf(DescribeTypeBrief(Info("SchemaShape"), registry, derived));
        const JsonView direct = Member(shape, "derived");
        ASSERT_TRUE(direct.IsArray());
        ASSERT_EQ(direct.Size(), 2U) << "the direct children only, by name";
        EXPECT_TRUE(ItemAt(direct, 0).TextEquals("SchemaCircle"));
        EXPECT_TRUE(ItemAt(direct, 1).TextEquals("SchemaSquare"));
    }

    TEST_F(SchemaExportTest, ListTypesFiltersByBaseAndByCreatable) {
        const size_t every = registry.All().size();
        EXPECT_EQ(NamesOf(DocOf(MakeListTypesRows(registry, {}, "", every, {}))).size(), every);

        ListTypesFilter below;
        below.base = &Info("SchemaShape");
        const Vector<String> all = NamesOf(DocOf(MakeListTypesRows(registry, below, "", every, {})));
        ASSERT_EQ(all.size(), 3U);
        EXPECT_EQ(all[0], "SchemaCircle");
        EXPECT_EQ(all[1], "SchemaDisc");
        EXPECT_EQ(all[2], "SchemaSquare");

        below.recursive = false;
        EXPECT_EQ(NamesOf(DocOf(MakeListTypesRows(registry, below, "", every, {}))).size(), 2U);

        ListTypesFilter creatable;
        creatable.creatableOnly = true;
        const Vector<String> made = NamesOf(DocOf(MakeListTypesRows(registry, creatable, "", every, {})));
        ASSERT_EQ(made.size(), 3U) << "only the types of a factory, and not the abstract base";
        EXPECT_EQ(made[0], "SchemaCircle");
        EXPECT_EQ(made[2], "SchemaSquare");

        ListTypesColumns columns;
        columns.parent = columns.icon = columns.fields = columns.methods = true;
        const JsonDoc listed = DocOf(MakeListTypesRows(registry, below, "", every, columns));
        const JsonView circle = EntryNamed(Member(listed, "types"), "SchemaCircle");
        ASSERT_TRUE(circle.IsValid());
        EXPECT_EQ(IntOf(circle, "fields"), 1);
        EXPECT_EQ(IntOf(circle, "methods"), 0);
        EXPECT_EQ(StringOf(circle, "parent"), "SchemaShape");
        EXPECT_EQ(StringOf(circle, "icon"), "circle");
    }

    namespace {

        /// A help lookup over two fields of the test types
        FieldHelpLookup TestHelp() {
            return [](StringView component, StringView field) -> StringView {
                if (component == "SchemaNode" && field == "id") {
                    return "Same as the LEAF id";
                }
                if (component == "SchemaDisc" && field == "radius") {
                    return "How big the disc is";
                }
                return {};
            };
        }

        JsonView RowNamed(JsonView answer, StringView name) {
            const JsonView row = EntryNamed(MemberOf(answer, "types"), name);
            EXPECT_TRUE(row.IsValid()) << String(name).c_str();
            return row;
        }

    }  // namespace

    TEST_F(SchemaExportTest, TheSummaryCountsWhatTheRowsOfEachGroupList) {
        for (const bool creatableOnly : {false, true}) {
            ListTypesFilter filter;
            filter.creatableOnly = creatableOnly;
            const JsonDoc summary = DocOf(MakeListTypesSummary(registry, filter));
            EXPECT_FALSE(MemberOf(summary, "types").IsValid()) << "the summary lists no type";
            EXPECT_FALSE(StringOf(summary, "hint").empty());
            EXPECT_EQ(static_cast<size_t>(IntOf(summary, "total").value_or(-1)), creatableOnly ? 3U : registry.All().size());

            const JsonView groups = Member(summary, "groups");
            ASSERT_EQ(groups.Size(), 1U) << "SchemaShape is the one factory base of the fixture";
            EXPECT_EQ(StringOf(ItemAt(groups, 0), "base"), "SchemaShape");

            ListTypesFilter below = filter;
            below.base = &Info("SchemaShape");
            const JsonDoc rows = DocOf(MakeListTypesRows(registry, below, "", 50, {}));
            EXPECT_EQ(IntOf(ItemAt(groups, 0), "count"), IntOf(rows, "total"));
            EXPECT_EQ(static_cast<size_t>(IntOf(rows, "total").value_or(-1)), NamesOf(rows).size());
        }
    }

    TEST_F(SchemaExportTest, ARowIsTheNameAloneUntilMembersAreAsked) {
        ListTypesFilter below;
        below.base = &Info("SchemaShape");
        const JsonDoc plain = DocOf(MakeListTypesRows(registry, below, "", 50, {}));
        EXPECT_FALSE(MemberOf(plain, "hint").IsValid());
        EXPECT_FALSE(MemberOf(plain, "truncated").IsValid());
        EXPECT_EQ(IntOf(plain, "total"), 3);
        const JsonView circle = RowNamed(plain, "SchemaCircle");
        EXPECT_EQ(circle.Size(), 1U);

        ListTypesColumns all;
        all.parent = all.purpose = all.icon = all.abstract = all.creatable = all.fields = all.methods = true;
        const JsonDoc full = DocOf(MakeListTypesRows(registry, below, "", 50, all));
        const JsonView fullCircle = RowNamed(full, "SchemaCircle");
        EXPECT_EQ(StringOf(fullCircle, "parent"), "SchemaShape");
        EXPECT_EQ(StringOf(fullCircle, "purpose"), "common");
        EXPECT_EQ(StringOf(fullCircle, "icon"), "circle");
        EXPECT_EQ(BoolOf(fullCircle, "abstract"), false);
        EXPECT_EQ(BoolOf(fullCircle, "creatable"), true);
        EXPECT_EQ(IntOf(fullCircle, "fields"), 1);
        EXPECT_EQ(IntOf(fullCircle, "methods"), 0);

        ListTypesColumns onlyParent;
        onlyParent.parent = true;
        const JsonDoc some = DocOf(MakeListTypesRows(registry, {}, "", 50, onlyParent));
        EXPECT_EQ(RowNamed(some, "SchemaLeaf").Size(), 1U) << "a type with no parent has no parent key, whatever is asked";
        EXPECT_EQ(RowNamed(some, "SchemaCircle").Size(), 2U);
    }

    TEST_F(SchemaExportTest, AQueryFindsByNameThenByFieldThenByHelpIgnoringCase) {
        const FieldHelpLookup help = TestHelp();
        for (const StringView query : {StringView("leaf"), StringView("LeAf")}) {
            const JsonDoc found = DocOf(MakeListTypesRows(registry, {}, query, 50, {}, help));
            const Vector<String> names = NamesOf(found);
            ASSERT_EQ(names.size(), 3U) << "SchemaLeaf by name, SchemaAllShapes by its field `leaf`, SchemaNode by the help of its `id`";
            EXPECT_EQ(names[0], "SchemaLeaf");
            EXPECT_EQ(names[1], "SchemaAllShapes");
            EXPECT_EQ(names[2], "SchemaNode");
            EXPECT_EQ(IntOf(found, "total"), 3);

            const JsonView byName = RowNamed(found, "SchemaLeaf");
            EXPECT_EQ(StringOf(byName, "match"), "name");
            EXPECT_FALSE(MemberOf(byName, "field").IsValid());
            const JsonView byField = RowNamed(found, "SchemaAllShapes");
            EXPECT_EQ(StringOf(byField, "match"), "field");
            EXPECT_EQ(StringOf(byField, "field"), "leaf");
            const JsonView byHelp = RowNamed(found, "SchemaNode");
            EXPECT_EQ(StringOf(byHelp, "match"), "help");
            EXPECT_EQ(StringOf(byHelp, "field"), "id");
            EXPECT_FALSE(HasKeyNamed(found, "help")) << "a row says where the text was found, never the text";
        }
        EXPECT_EQ(NamesOf(DocOf(MakeListTypesRows(registry, {}, "leaf", 50, {}))).size(), 2U) << "no lookup, no help matches";
    }

    TEST_F(SchemaExportTest, AQueryLooksOnlyAtTheOwnFieldsAndKeepsTheBaseAndCreatableFilters) {
        EXPECT_EQ(NamesOf(DocOf(MakeListTypesRows(registry, {}, "radius", 50, {}))).size(), 1U) << "SchemaDisc inherits `radius` and does not match";

        ListTypesFilter below;
        below.base = &Info("SchemaShape");
        const Vector<String> inShapes = NamesOf(DocOf(MakeListTypesRows(registry, below, "schema", 50, {})));
        ASSERT_EQ(inShapes.size(), 3U);
        EXPECT_EQ(inShapes[0], "SchemaCircle");

        ListTypesFilter creatable;
        creatable.creatableOnly = true;
        EXPECT_EQ(NamesOf(DocOf(MakeListTypesRows(registry, creatable, "schema", 50, {}))).size(), 3U);
    }

    TEST_F(SchemaExportTest, LimitCutsTheRowsAndTheHintSaysHowToNarrow) {
        const JsonDoc cut = DocOf(MakeListTypesRows(registry, {}, "schema", 4, {}));
        EXPECT_EQ(NamesOf(cut).size(), 4U);
        EXPECT_EQ(static_cast<size_t>(IntOf(cut, "total").value_or(-1)), registry.All().size());
        EXPECT_EQ(BoolOf(cut, "truncated"), true);
        EXPECT_FALSE(StringOf(cut, "hint").empty());

        const JsonDoc whole = DocOf(MakeListTypesRows(registry, {}, "schema", registry.All().size(), {}));
        EXPECT_FALSE(MemberOf(whole, "truncated").IsValid());
        EXPECT_FALSE(MemberOf(whole, "hint").IsValid());
    }

    TEST_F(SchemaExportTest, ARowsAnswerWithNoRowHasAHint) {
        const JsonDoc none = DocOf(MakeListTypesRows(registry, {}, "no such text", 50, {}));
        ExpectEmptyArray(Member(none, "types"));
        EXPECT_EQ(IntOf(none, "total"), 0);
        EXPECT_FALSE(StringOf(none, "hint").empty());
        EXPECT_FALSE(MemberOf(none, "truncated").IsValid());
    }

    TEST_F(SchemaExportOrderTest, TheTiersDoNotDependOnTheOrderOfRegistration) {
        TypeRegistry forward;
        TypeRegistry backward;
        Fill(forward, false);
        Fill(backward, true);
        const FieldHelpLookup help = TestHelp();

        EXPECT_EQ(WrittenText(MakeListTypesSummary(forward, {})), WrittenText(MakeListTypesSummary(backward, {})));
        ListTypesColumns columns;
        columns.fields = true;
        EXPECT_EQ(WrittenText(MakeListTypesRows(forward, {}, "leaf", 50, columns, help)), WrittenText(MakeListTypesRows(backward, {}, "leaf", 50, columns, help)));
        EXPECT_EQ(WrittenText(MakeListTypesRows(forward, {}, "", 50, columns)), WrittenText(MakeListTypesRows(backward, {}, "", 50, columns)));
        DescribeTypeSections everything;
        everything.methods = everything.allEvents = everything.derived = everything.help = true;
        EXPECT_EQ(WrittenText(DescribeTypeBrief(Require(forward.Find("SchemaShape")), forward, everything, help)),
                  WrittenText(DescribeTypeBrief(Require(backward.Find("SchemaShape")), backward, everything, help)));
    }

    TEST_F(SchemaExportTest, TheBriefIsTheMinimalDescribeTypeAndTheExtrasComeOneByOne) {
        const JsonDoc brief = DocOf(DescribeTypeBrief(Info("SchemaDisc"), registry, {}));
        EXPECT_EQ(StringOf(brief, "name"), "SchemaDisc");
        EXPECT_EQ(StringOf(brief, "parent"), "SchemaCircle");
        EXPECT_EQ(StringOf(brief, "factoryBase"), "SchemaShape");
        EXPECT_EQ(BoolOf(brief, "creatable"), true);
        EXPECT_EQ(IntOf(brief, "derivedCount"), 0);
        const JsonView bases = Member(brief, "bases");
        ASSERT_EQ(bases.Size(), 2U);
        EXPECT_TRUE(ItemAt(bases, 0).TextEquals("SchemaCircle"));
        const JsonView allFields = Member(brief, "allFields");
        ASSERT_EQ(allFields.Size(), 2U);
        EXPECT_EQ(StringOf(ItemAt(allFields, 0), "owner"), "SchemaCircle");
        EXPECT_EQ(StringOf(ItemAt(allFields, 1), "owner"), "SchemaDisc");
        for (const StringView key : {StringView("fields"), StringView("methods"), StringView("allEvents"), StringView("derived"), StringView("help")}) {
            EXPECT_FALSE(HasKeyNamed(brief, key)) << String(key).c_str();
        }

        EXPECT_EQ(IntOf(DocOf(DescribeTypeBrief(Info("SchemaShape"), registry, {})), "derivedCount"), 2);

        DescribeTypeSections derived;
        derived.derived = true;
        const JsonDoc shape = DocOf(DescribeTypeBrief(Info("SchemaShape"), registry, derived));
        const JsonView names = Member(shape, "derived");
        ASSERT_EQ(names.Size(), 2U);
        EXPECT_TRUE(ItemAt(names, 0).TextEquals("SchemaCircle"));
        EXPECT_EQ(IntOf(shape, "derivedCount"), 2) << "the count stays with the list";
        EXPECT_FALSE(HasKeyNamed(shape, "methods"));

        DescribeTypeSections methods;
        methods.methods = true;
        const JsonDoc withMethods = DocOf(DescribeTypeBrief(Info("SchemaMethods"), registry, methods));
        EXPECT_EQ(Member(withMethods, "methods").Size(), 5U);
        EXPECT_FALSE(HasKeyNamed(withMethods, "allEvents"));

        DescribeTypeSections events;
        events.allEvents = true;
        const JsonDoc withEvents = DocOf(DescribeTypeBrief(Info("SchemaGizmo"), registry, events));
        EXPECT_TRUE(Member(withEvents, "allEvents").IsArray());
        EXPECT_GT(Member(withEvents, "allEvents").Size(), 0U);
        EXPECT_FALSE(HasKeyNamed(withEvents, "methods"));
    }

    TEST_F(SchemaExportTest, TheBriefCarriesHelpOnlyWhenAskedAndALookupIsSet) {
        const FieldHelpLookup help = TestHelp();
        DescribeTypeSections asked;
        asked.help = true;

        EXPECT_FALSE(HasKeyNamed(DocOf(DescribeTypeBrief(Info("SchemaDisc"), registry, {}, help)), "help")) << "a lookup alone adds nothing";
        EXPECT_FALSE(HasKeyNamed(DocOf(DescribeTypeBrief(Info("SchemaDisc"), registry, asked)), "help")) << "no lookup, no text";

        const JsonDoc withHelp = DocOf(DescribeTypeBrief(Info("SchemaDisc"), registry, asked, help));
        const JsonView allFields = Member(withHelp, "allFields");
        EXPECT_EQ(StringOf(ItemAt(allFields, 0), "help"), "How big the disc is");
        EXPECT_FALSE(MemberOf(ItemAt(allFields, 1), "help").IsValid()) << "a field with no text has no help key";
    }

    TEST_F(SchemaExportTest, TheBriefIsSmallerThanTheFullDescribeType) {
        for (const StringView name : {StringView("SchemaDisc"), StringView("SchemaMethods"), StringView("SchemaGizmo")}) {
            EXPECT_LT(WrittenText(DescribeTypeBrief(Info(name), registry, {})).size(), WrittenText(DescribeTypeSchema(Info(name), registry)).size()) << String(name).c_str();
        }
    }

    TEST_F(SchemaExportTest, AFieldWithNoAttributeWritesAnEmptyObject) {
        const String text = WrittenText(MakeTypeSchemaEntry(Info("SchemaAttributed"), registry));
        EXPECT_NE(text.find(R"({"attributes":{},"name":"plain",)"), String::npos) << text.c_str();
    }

    TEST_F(SchemaExportTest, ATypeInsideATypeNestsAsDeepAsTheFieldIs) {
        const JsonView table = TypeOfField(Entry("SchemaNested"), "table");
        EXPECT_EQ(KindOf(table), "map");
        EXPECT_EQ(KindOf(Member(table, "key")), "int32");
        const JsonView choice = Member(table, "element");
        ASSERT_TRUE(choice.IsValid());
        EXPECT_EQ(KindOf(choice), "variant");
        const JsonView alternatives = Member(choice, "alternatives");
        ASSERT_TRUE(alternatives.IsArray());
        ASSERT_EQ(alternatives.Size(), 2U);
        EXPECT_EQ(KindOf(ItemAt(alternatives, 1)), "list");
        EXPECT_EQ(KindOf(Member(ItemAt(alternatives, 1), "element")), "string");
    }

    // The text of the reflected answers equals the reference writer of `SchemaExportReference.h`, whatever order the types were registered in
    TEST_F(SchemaExportReferenceTest, TheReflectedTextEqualsTheReference) {
        for (const bool reversed : {false, true}) {
            TypeRegistry registry;
            Fill(registry, reversed);
            SchemaLeaf leaf;
            ControlRoots roots;
            roots.Register("zeta", ControlRoot{[&leaf, &registry] { return TypedRef{&leaf, &Require(registry.Find("SchemaLeaf"))}; }});
            roots.Register("alpha", ControlRoot{});

            EXPECT_EQ(WrittenText(MakeSchemaAnswer(registry, roots)), ReferenceSchemaText(registry, roots)) << "schema, reversed " << reversed;

            for (const TypeInfo* info : registry.All()) {
                EXPECT_EQ(WrittenText(DescribeTypeSchema(*info, registry)), ReferenceDescribeTypeText(*info, registry)) << "describe_type " << info->Name().data();
            }

            ListTypesFilter below;
            below.base = &Require(registry.Find("SchemaShape"));
            ListTypesFilter direct = below;
            direct.recursive = false;
            ListTypesFilter creatable;
            creatable.creatableOnly = true;
            ListTypesFilter creatableBelow = below;
            creatableBelow.creatableOnly = true;
            for (const ListTypesFilter& filter : {ListTypesFilter{}, below, direct, creatable, creatableBelow}) {
                EXPECT_EQ(WrittenText(MakeListTypesAnswer(registry, filter)), ReferenceListTypesText(registry, filter));
            }
        }
    }

    TEST_F(SchemaExportReferenceTest, TheRealRegistryWritesTheSameTextAsTheReference) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const ControlRoots roots;
        EXPECT_TRUE(WrittenText(MakeSchemaAnswer(registry, roots)) == ReferenceSchemaText(registry, roots));
    }

    // The bytes of the three answers over a small registry, printed once from the DOM they replaced: the reference writer and the generated one could share a mistake
    TEST_F(SchemaExportReferenceTest, ASmallRegistryWritesTheseBytes) {
        TypeRegistry registry;
        Add<SchemaLeaf>(registry);
        Add<SchemaShape>(registry);
        Add<SchemaCircle, SchemaShape, SchemaShape>(registry);
        Add<SchemaAttributed>(registry);
        SchemaLeaf leaf;
        ControlRoots roots;
        roots.Register("zeta", ControlRoot{[&leaf, &registry] { return TypedRef{&leaf, &Require(registry.Find("SchemaLeaf"))}; }});
        roots.Register("alpha", ControlRoot{});

        EXPECT_EQ(
            WrittenText(MakeSchemaAnswer(registry, roots)),
            R"json({"events":[],"factories":[{"base":"SchemaShape","derived":["SchemaCircle"]}],"roots":[{"name":"alpha"},{"name":"zeta","type":"SchemaLeaf"}],"types":[{"abstract":false,"creatable":false,"fields":[{"attributes":{"range":[0.0,1.0],"step":0.05,"tooltip":"Share of the screen"},"name":"opacity","type":{"kind":"float"}},{"attributes":{"hidden":true,"readonly":true,"required":true},"name":"flags","type":{"kind":"bool"}},{"attributes":{},"name":"plain","type":{"kind":"int32"}}],"icon":"","methods":[],"name":"SchemaAttributed","purpose":"common"},{"abstract":false,"creatable":true,"factoryBase":"SchemaShape","fields":[{"attributes":{},"name":"radius","type":{"kind":"float"}}],"icon":"circle","methods":[],"name":"SchemaCircle","parent":"SchemaShape","purpose":"common"},{"abstract":false,"creatable":false,"fields":[{"attributes":{},"name":"id","type":{"kind":"int32"}}],"icon":"","methods":[],"name":"SchemaLeaf","purpose":"common"},{"abstract":true,"creatable":false,"fields":[],"icon":"","methods":[],"name":"SchemaShape","purpose":"common"}],"version":1})json");
        EXPECT_EQ(
            WrittenText(DescribeTypeSchema(Require(registry.Find("SchemaCircle")), registry)),
            R"json({"abstract":false,"allEvents":[],"allFields":[{"attributes":{},"name":"radius","owner":"SchemaCircle","type":{"kind":"float"}}],"bases":["SchemaShape"],"creatable":true,"derived":[],"factoryBase":"SchemaShape","fields":[{"attributes":{},"name":"radius","type":{"kind":"float"}}],"icon":"circle","methods":[],"name":"SchemaCircle","parent":"SchemaShape","purpose":"common"})json");
        EXPECT_EQ(
            WrittenText(MakeListTypesAnswer(registry, {})),
            R"json({"types":[{"abstract":false,"creatable":false,"fields":3,"icon":"","methods":0,"name":"SchemaAttributed","purpose":"common"},{"abstract":false,"creatable":true,"fields":1,"icon":"circle","methods":0,"name":"SchemaCircle","parent":"SchemaShape","purpose":"common"},{"abstract":false,"creatable":false,"fields":1,"icon":"","methods":0,"name":"SchemaLeaf","purpose":"common"},{"abstract":true,"creatable":false,"fields":0,"icon":"","methods":0,"name":"SchemaShape","purpose":"common"}]})json");
    }

    TEST_F(SchemaExportOrderTest, TheOrderOfRegistrationDoesNotShow) {
        TypeRegistry forward;
        TypeRegistry backward;
        Fill(forward, false);
        Fill(backward, true);
        const ControlRoots roots;

        EXPECT_EQ(WrittenText(MakeSchemaAnswer(forward, roots)), WrittenText(MakeSchemaAnswer(backward, roots)));
        EXPECT_EQ(WrittenText(MakeListTypesAnswer(forward, {})), WrittenText(MakeListTypesAnswer(backward, {})));
        EXPECT_EQ(WrittenText(DescribeTypeSchema(Require(forward.Find("SchemaShape")), forward)), WrittenText(DescribeTypeSchema(Require(backward.Find("SchemaShape")), backward)));
    }

    TEST_F(SchemaExportEmptyTest, AnEmptyRegistryGivesAnEmptyDocument) {
        const TypeRegistry empty;
        const JsonDoc schema = DocOf(MakeSchemaAnswer(empty, ControlRoots()));
        ExpectEmptyArray(Member(schema, "types"));
        ExpectEmptyArray(Member(schema, "events"));
        ExpectEmptyArray(Member(schema, "factories"));
        ExpectEmptyArray(Member(schema, "roots"));
        ExpectEmptyArray(Member(DocOf(MakeListTypesAnswer(empty, {})), "types"));
    }

    TEST_F(SchemaExportTest, DescribeTypeListsTheEventMembersOfTheChainWithWhatAClientMayDo) {
        DescribeTypeSections events;
        events.allEvents = true;
        const JsonDoc gadget = DocOf(DescribeTypeBrief(Info("SchemaGadget"), registry, events));
        const JsonView own = Member(gadget, "allEvents");
        ASSERT_TRUE(own.IsArray());
        ASSERT_EQ(own.Size(), 2U);
        EXPECT_EQ(StringOf(ItemAt(own, 0), "name"), "opened");
        EXPECT_EQ(BoolOf(ItemAt(own, 0), "emit"), true);
        EXPECT_EQ(BoolOf(ItemAt(own, 0), "interns"), false);
        EXPECT_EQ(StringOf(ItemAt(own, 0), "owner"), "SchemaGadget");
        EXPECT_EQ(StringOf(ItemAt(own, 0), "payload"), "SchemaOpenEvent");
        EXPECT_EQ(StringOf(ItemAt(own, 1), "name"), "closed");
        EXPECT_EQ(BoolOf(ItemAt(own, 1), "emit"), false) << "the payload did not opt in";

        // The parent's members first; the child's `opened` hides the parent's and is listed once
        const JsonDoc gizmo = DocOf(DescribeTypeBrief(Info("SchemaGizmo"), registry, events));
        const JsonView chain = Member(gizmo, "allEvents");
        ASSERT_EQ(chain.Size(), 4U);
        const char* const names[] = {"closed", "tagged", "opened", "data"};
        const char* const owners[] = {"SchemaGadget", "SchemaGizmo", "SchemaGizmo", "SchemaGizmo"};
        for (size_t i = 0; i < 4; ++i) {
            EXPECT_EQ(StringOf(ItemAt(chain, i), "name"), names[i]);
            EXPECT_EQ(StringOf(ItemAt(chain, i), "owner"), owners[i]);
        }
        EXPECT_EQ(BoolOf(ItemAt(chain, 2), "emit"), false) << "the nearest declaration decides, and its payload did not opt in";
        EXPECT_EQ(StringOf(ItemAt(chain, 2), "payload"), "SchemaClosedEvent");
        EXPECT_EQ(BoolOf(ItemAt(chain, 1), "emit"), true);
        EXPECT_EQ(BoolOf(ItemAt(chain, 1), "interns"), true) << "its payload holds a PoolString";
    }

    TEST_F(SchemaExportTest, ATypeWithNoEventMemberWritesAnEmptyList) {
        DescribeTypeSections events;
        events.allEvents = true;
        ExpectEmptyArray(Member(DocOf(DescribeTypeBrief(Info("SchemaLeaf"), registry, events)), "allEvents"));
        EXPECT_FALSE(HasKeyNamed(MemberOf(schema, "types"), "allEvents")) << "`schema` entries do not list them";
    }

    TEST_F(SchemaExportPayloadTest, AnEventWhosePayloadIsNotRegisteredHasNoPayloadAndDoesNotIntern) {
        TypeRegistry registry;
        Add<SchemaGizmo, SchemaGadget>(registry);
        Add<SchemaGadget>(registry);
        EXPECT_EQ(
            WrittenText(DescribeTypeSchema(Require(registry.Find("SchemaGizmo")), registry)),
            R"json({"abstract":false,"allEvents":[{"emit":false,"interns":false,"name":"closed","owner":"SchemaGadget"},{"emit":true,"interns":false,"name":"tagged","owner":"SchemaGizmo"},{"emit":false,"interns":false,"name":"opened","owner":"SchemaGizmo"},{"emit":false,"interns":false,"name":"data","owner":"SchemaGizmo"}],"allFields":[],"bases":["SchemaGadget"],"creatable":false,"derived":[],"fields":[],"icon":"","methods":[],"name":"SchemaGizmo","parent":"SchemaGadget","purpose":"common"})json");
    }

    // The real registry holds the types of the tests too: an event member of a test type is there with `emit`
    TEST_F(SchemaExportEngineTest, TheRealRegistryDescribesAnEventMemberOfAType) {
        const TypeRegistry& registry = TypeRegistry::GetInstance();
        const TypeInfo* const gadget = registry.Find("SchemaGadget");
        ASSERT_NE(gadget, nullptr);
        DescribeTypeSections sections;
        sections.allEvents = true;
        const JsonDoc described = DocOf(DescribeTypeBrief(*gadget, registry, sections));
        const JsonView events = Member(described, "allEvents");
        ASSERT_EQ(events.Size(), 2U);
        EXPECT_EQ(BoolOf(ItemAt(events, 0), "emit"), true);
    }

    TEST_F(SchemaExportEngineTest, TheRealRegistryHasTheWidgetFactoryAndNoHash) {
        const JsonDoc schema = DocOf(MakeSchemaAnswer(TypeRegistry::GetInstance(), ControlRoots()));
        EXPECT_GT(schema.Text().size(), 0U);
        EXPECT_FALSE(HasKeyNamed(schema, "hash") || HasKeyNamed(schema, "typeHash")) << "a hash is never exported";

        const JsonView factories = Member(schema, "factories");
        ASSERT_TRUE(factories.IsArray());
        JsonView widgets;
        for (const JsonView factory : factories.Items()) {
            if (StringOf(factory, "base") == "IWidget") {
                widgets = factory;
            }
        }
        ASSERT_TRUE(widgets.IsValid());
        EXPECT_EQ(StringOf(widgets, "elementName"), "widget");
        const JsonView derived = Member(widgets, "derived");
        ASSERT_TRUE(derived.IsArray());
        EXPECT_GT(derived.Size(), 0U);
        for (const JsonView name : derived.Items()) {
            EXPECT_TRUE(name.IsString());
        }
    }

}  // namespace BECore::Tests
