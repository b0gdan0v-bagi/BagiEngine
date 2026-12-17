#include <BECore/Control/JsonTape.h>
#include <BECore/Widgets/XmlShapeTree.h>
#include <Common/Printers.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        // A root with a wrapped list of groups (which nest a flat list of items) and a flat list of tags
        const XmlShape& ItemShape() {
            static const XmlShape shape{.attributes = {{.name = "id", .kind = XmlAttributeKind::Integer, .required = true}, {.name = "label"}}};
            return shape;
        }

        const XmlShape& GroupShape() {
            static const XmlShape shape{.attributes = {{.name = "name", .required = true}, {.name = "weight", .kind = XmlAttributeKind::Unsigned, .range = XmlShapeRange{1, 1000}}},
                                        .lists = {{.name = "items", .element = "item", .shape = &ItemShape()}}};
            return shape;
        }

        const XmlShape& TagShape() {
            static const XmlShape shape{.attributes = {{.name = "text"}}};
            return shape;
        }

        const XmlShape& RootShape() {
            static const XmlShape shape{
                .attributes = {{.name = "name", .required = true}, {.name = "size", .kind = XmlAttributeKind::Integer, .range = XmlShapeRange{0, 100}}, {.name = "stamp", .readOnly = true}},
                .lists = {{.name = "groups", .element = "group", .wrapper = "groups", .shape = &GroupShape()}, {.name = "tags", .element = "tag", .shape = &TagShape()}}};
            return shape;
        }

        constexpr StringView kFile =
            R"(<Cfg name="x" size="05" extra="1">
  <!-- kept by the file, not by the tree -->
  <groups>
    <group name="a" weight="10"><item id="1" label=""/><item id="2"/></group>
    <group name="b"/>
  </groups>
  <tag text="t1"/>
  <unknown/>
  <tag text="t2"/>
</Cfg>)";

        constexpr StringView kForm =
            R"(<Cfg name="x" size="5"><groups><group name="a" weight="10"><item id="1" label=""/><item id="2"/></group><group name="b"/></groups><tag text="t1"/><tag text="t2"/></Cfg>)";

        XmlShapeElement ReadFile(StringView text) {
            pugi::xml_document document;
            EXPECT_TRUE(document.load_buffer(text.data(), text.size()));
            auto tree = ReadShapeTree(document.document_element(), RootShape());
            EXPECT_TRUE(tree.has_value());
            return tree ? eastl::move(*tree) : MakeShapeElement(RootShape());
        }

        String Json(const XmlShapeElement& element) {
            String text;
            JsonWriter writer(text);
            WriteShapeJson(element, writer);
            return text;
        }

        /// Reads @p text as an element of the root shape; the refusal's code and message otherwise
        std::expected<XmlShapeElement, PropertyError> ReadJson(StringView text) {
            JsonTape tape;
            EXPECT_TRUE(tape.Parse(text).has_value());
            return ReadShapeJson(JsonView(tape, 0), RootShape(), "");
        }

        PropertyError Refusal(const std::expected<XmlShapeElement, PropertyError>& result) {
            EXPECT_FALSE(result.has_value());
            return result ? PropertyError{PropertyErrorCode::hidden, {}} : result.error();
        }

    }  // namespace

    TEST(XmlShapeTest, FormKeepsTheFilesOwnNamesAndRoundTripsAsEqualText) {
        const XmlShapeElement tree = ReadFile(kFile);
        const String form = WriteShapeForm(tree, "Cfg");
        EXPECT_EQ(form, kForm);

        const auto again = ParseShapeForm(form, RootShape());
        ASSERT_TRUE(again.has_value());
        EXPECT_EQ(WriteShapeForm(*again, "Cfg"), form);
    }

    TEST(XmlShapeTest, TheTreeHoldsWhatTheShapeNamesInTheFilesOrder) {
        const XmlShapeElement tree = ReadFile(kFile);
        ASSERT_NE(tree.FindAttribute("size"), nullptr);
        EXPECT_EQ(*tree.FindAttribute("size"), "5");  // canonical: `05` and `5` are one value
        EXPECT_EQ(tree.FindAttribute("stamp"), nullptr);
        EXPECT_EQ(tree.FindAttribute("extra"), nullptr);

        const Vector<XmlShapeElement>* tags = tree.FindList("tags");
        ASSERT_NE(tags, nullptr);
        ASSERT_EQ(tags->size(), 2u);
        EXPECT_EQ(*(*tags)[0].FindAttribute("text"), "t1");
        EXPECT_EQ(*(*tags)[1].FindAttribute("text"), "t2");
    }

    TEST(XmlShapeTest, AMissingWrapperIsAnEmptyListAndAnEmptyOneToo) {
        pugi::xml_document missing;
        ASSERT_TRUE(missing.load_string(R"(<Cfg name="x"/>)"));
        pugi::xml_document empty;
        ASSERT_TRUE(empty.load_string(R"(<Cfg name="x"><groups/></Cfg>)"));

        const auto fromMissing = ReadShapeTree(missing.document_element(), RootShape());
        const auto fromEmpty = ReadShapeTree(empty.document_element(), RootShape());
        ASSERT_TRUE(fromMissing.has_value());
        ASSERT_TRUE(fromEmpty.has_value());
        EXPECT_TRUE(fromMissing->FindList("groups")->empty());
        EXPECT_EQ(WriteShapeForm(*fromMissing, "Cfg"), WriteShapeForm(*fromEmpty, "Cfg"));
        EXPECT_EQ(WriteShapeForm(*fromMissing, "Cfg"), R"(<Cfg name="x"/>)");
    }

    TEST(XmlShapeTest, AnUnsetAttributeIsAbsentAndAnEmptyTextIsAValue) {
        const XmlShapeElement tree = ReadFile(kFile);
        const XmlShapeElement& group = (*tree.FindList("groups"))[0];
        const XmlShapeElement& withLabel = (*group.FindList("items"))[0];
        const XmlShapeElement& withoutLabel = (*group.FindList("items"))[1];

        ASSERT_NE(withLabel.FindAttribute("label"), nullptr);
        EXPECT_EQ(*withLabel.FindAttribute("label"), "");
        EXPECT_EQ(withoutLabel.FindAttribute("label"), nullptr);
        EXPECT_EQ(Json(withLabel), R"({"id":1,"label":""})");
        EXPECT_EQ(Json(withoutLabel), R"({"id":2})");
    }

    TEST(XmlShapeTest, TheSnapshotListsAttributesThenListsAndAnEmptyListIsAnArray) {
        EXPECT_EQ(Json(ReadFile(kFile)),
                  R"({"name":"x","size":5,"groups":[{"name":"a","weight":10,"items":[{"id":1,"label":""},{"id":2}]},{"name":"b","items":[]}],"tags":[{"text":"t1"},{"text":"t2"}]})");
    }

    TEST(XmlShapeTest, ANumberThatDoesNotParseRefusesTheFileWithThePlace) {
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(R"(<Cfg name="x"><groups><group name="a"/><group name="b" weight="heavy"/></groups></Cfg>)"));
        const auto tree = ReadShapeTree(document.document_element(), RootShape());
        ASSERT_FALSE(tree.has_value());
        EXPECT_NE(tree.error().find("groups[1].weight"), String::npos) << tree.error();
    }

    TEST(XmlShapeTest, AValueOutOfItsRangeOrAMissingRequiredOneStillLoads) {
        pugi::xml_document document;
        ASSERT_TRUE(document.load_string(R"(<Cfg size="500"><groups><group weight="0"/></groups></Cfg>)"));
        const auto tree = ReadShapeTree(document.document_element(), RootShape());
        ASSERT_TRUE(tree.has_value());
        EXPECT_EQ(*tree->FindAttribute("size"), "500");
        EXPECT_EQ(tree->FindAttribute("name"), nullptr);
    }

    TEST(XmlShapeTest, APathResolvesToAnAttributeAListAnElementOrTheRoot) {
        XmlShapeElement tree = ReadFile(kFile);

        const auto attribute = ResolveShapePath(tree, "groups[0].items[1].id");
        ASSERT_TRUE(attribute.has_value());
        EXPECT_EQ(attribute->kind, XmlShapeTargetKind::Attribute);
        EXPECT_EQ(attribute->member, 0u);
        ASSERT_NE(attribute->element->FindAttribute("id"), nullptr);
        EXPECT_EQ(*attribute->element->FindAttribute("id"), "2");

        const auto list = ResolveShapePath(tree, "groups[0].items");
        ASSERT_TRUE(list.has_value());
        EXPECT_EQ(list->kind, XmlShapeTargetKind::List);
        EXPECT_EQ(list->element->lists[list->member].size(), 2u);

        const auto element = ResolveShapePath(tree, "groups[1]");
        ASSERT_TRUE(element.has_value());
        EXPECT_EQ(element->kind, XmlShapeTargetKind::Element);
        EXPECT_EQ(element->index, 1u);
        EXPECT_EQ(element->parent, &tree);
        EXPECT_EQ(*element->element->FindAttribute("name"), "b");

        const auto root = ResolveShapePath(tree, "");
        ASSERT_TRUE(root.has_value());
        EXPECT_EQ(root->kind, XmlShapeTargetKind::Element);
        EXPECT_EQ(root->element, &tree);
        EXPECT_EQ(root->parent, nullptr);
    }

    TEST(XmlShapeTest, APathThatDoesNotFitTheTreeIsRefusedWithItsCode) {
        const XmlShapeElement tree = ReadFile(kFile);
        const auto code = [&](StringView path) {
            const auto result = ResolveShapePath(tree, path);
            EXPECT_FALSE(result.has_value()) << String(path).c_str();
            return result ? PropertyErrorCode::hidden : result.error().code;
        };

        EXPECT_EQ(code("groups[2]"), PropertyErrorCode::not_found);  // past the end
        EXPECT_EQ(code("groups[0].items[2].id"), PropertyErrorCode::not_found);
        EXPECT_EQ(code("groups[0].colour"), PropertyErrorCode::not_found);  // no such name
        EXPECT_EQ(code("name.first"), PropertyErrorCode::not_found);        // below a value
        EXPECT_EQ(code("groups.name"), PropertyErrorCode::invalid_path);    // a list wants an index
        EXPECT_EQ(code("name[0]"), PropertyErrorCode::not_found);           // an index on a value
        EXPECT_EQ(code("[0]"), PropertyErrorCode::invalid_path);
        EXPECT_EQ(code("groups[0"), PropertyErrorCode::invalid_path);
        EXPECT_EQ(code("tags[\"a\"]"), PropertyErrorCode::invalid_path);  // a key
    }

    TEST(XmlShapeTest, ASetChecksKindRangeAndReadOnly) {
        XmlShapeElement tree = ReadFile(kFile);
        const auto code = [&](size_t attribute, const PropertyValue& value) {
            const auto result = SetShapeAttribute(tree, attribute, value, "");
            return result ? PropertyErrorCode::hidden : result.error().code;
        };

        EXPECT_EQ(code(1, PropertyValue(int64_t{101})), PropertyErrorCode::out_of_range);
        EXPECT_EQ(code(1, PropertyValue(int64_t{-1})), PropertyErrorCode::out_of_range);
        EXPECT_EQ(code(1, PropertyValue(2.0)), PropertyErrorCode::type_mismatch);
        EXPECT_EQ(code(1, PropertyValue(String("7"))), PropertyErrorCode::type_mismatch);
        EXPECT_EQ(code(0, PropertyValue(int64_t{7})), PropertyErrorCode::type_mismatch);
        EXPECT_EQ(code(2, PropertyValue(String("v"))), PropertyErrorCode::read_only);
        EXPECT_EQ(code(0, PropertyValue(String(XmlShapeLimits::kMaxTextBytes + 1, 'a'))), PropertyErrorCode::out_of_range);
        EXPECT_EQ(code(0, PropertyValue(String("a\0b", 3))), PropertyErrorCode::out_of_range);
        EXPECT_EQ(*tree.FindAttribute("size"), "5") << "a refused write changes nothing";

        EXPECT_EQ(code(1, PropertyValue(uint64_t{42})), PropertyErrorCode::hidden);
        EXPECT_EQ(*tree.FindAttribute("size"), "42");
        EXPECT_EQ(std::get<int64_t>(*GetShapeAttribute(tree, 1)), 42);
    }

    TEST(XmlShapeTest, AnUnsignedAttributeRefusesANegativeNumberAndAValueOutsideItsRange) {
        XmlShapeElement group = MakeShapeElement(GroupShape());
        const auto code = [&](const PropertyValue& value) {
            const auto result = SetShapeAttribute(group, 1, value, "");
            return result ? PropertyErrorCode::hidden : result.error().code;
        };
        EXPECT_EQ(code(PropertyValue(int64_t{-1})), PropertyErrorCode::out_of_range);
        EXPECT_EQ(code(PropertyValue(uint64_t{1001})), PropertyErrorCode::out_of_range);
        EXPECT_EQ(code(PropertyValue(std::numeric_limits<uint64_t>::max())), PropertyErrorCode::out_of_range);
        EXPECT_EQ(code(PropertyValue(uint64_t{1000})), PropertyErrorCode::hidden);
    }

    TEST(XmlShapeTest, JsonOfTheSnapshotReadsBackAsTheSameForm) {
        const XmlShapeElement tree = ReadFile(kFile);
        const auto back = ReadJson(Json(tree));
        ASSERT_TRUE(back.has_value());
        EXPECT_EQ(WriteShapeForm(*back, "Cfg"), kForm);
    }

    TEST(XmlShapeTest, AKeyLeftOutIsAnUnsetAttributeOrAnEmptyList) {
        const auto element = ReadJson(R"({"name":"only"})");
        ASSERT_TRUE(element.has_value());
        EXPECT_EQ(WriteShapeForm(*element, "Cfg"), R"(<Cfg name="only"/>)");
    }

    TEST(XmlShapeTest, JsonIsReadStrictlyWithThePlaceOfTheFault) {
        const PropertyError unknown = Refusal(ReadJson(R"({"name":"x","groups":[{"name":"a","colour":"red"}]})"));
        EXPECT_EQ(unknown.code, PropertyErrorCode::not_found);
        EXPECT_NE(unknown.message.find("groups[0]"), String::npos) << unknown.message;
        EXPECT_NE(unknown.message.find("colour"), String::npos) << unknown.message;

        const PropertyError wrongType = Refusal(ReadJson(R"({"name":"x","size":"big"})"));
        EXPECT_EQ(wrongType.code, PropertyErrorCode::type_mismatch);
        EXPECT_NE(wrongType.message.find("size"), String::npos) << wrongType.message;

        EXPECT_EQ(Refusal(ReadJson(R"({"name":"x","size":2.5})")).code, PropertyErrorCode::type_mismatch);
        EXPECT_EQ(Refusal(ReadJson(R"({"name":"x","groups":{"name":"a"}})")).code, PropertyErrorCode::type_mismatch);
        EXPECT_EQ(Refusal(ReadJson(R"({"name":"x","groups":[3]})")).code, PropertyErrorCode::type_mismatch);

        const PropertyError range = Refusal(ReadJson(R"({"name":"x","groups":[{"name":"a","items":[],"weight":1001}]})"));
        EXPECT_EQ(range.code, PropertyErrorCode::out_of_range);
        EXPECT_NE(range.message.find("groups[0].weight"), String::npos) << range.message;

        const PropertyError missing = Refusal(ReadJson(R"({"name":"x","groups":[{"name":"a","items":[{"label":"l"}]}]})"));
        EXPECT_EQ(missing.code, PropertyErrorCode::not_found);
        EXPECT_NE(missing.message.find("groups[0].items[0]"), String::npos) << missing.message;
        EXPECT_NE(missing.message.find("id"), String::npos) << missing.message;

        EXPECT_EQ(Refusal(ReadJson(R"({"name":"x","name":"y"})")).code, PropertyErrorCode::type_mismatch);
        EXPECT_EQ(Refusal(ReadJson(R"({"size":1})")).code, PropertyErrorCode::not_found);
    }

    TEST(XmlShapeTest, ATextOverTheLimitIsRefusedInJson) {
        String text = R"({"name":")";
        text.append(XmlShapeLimits::kMaxTextBytes + 1, 'a');
        text += R"("})";
        EXPECT_EQ(Refusal(ReadJson(text)).code, PropertyErrorCode::out_of_range);
    }

    TEST(XmlShapeTest, ListsAreAllOrNothing) {
        const auto good = ReadJson(R"({"name":"x","tags":[{"text":"a"},{"text":"b"}]})");
        EXPECT_TRUE(good.has_value());
        // The second tag is wrong, so the first is not kept either
        EXPECT_FALSE(ReadJson(R"({"name":"x","tags":[{"text":"a"},{"text":3}]})").has_value());
    }

}  // namespace BECore::Tests
