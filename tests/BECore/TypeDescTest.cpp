#include <BECore/File/Path.h>
#include <BECore/Math/IVec2.h>
#include <BECore/Math/Mat4d.h>
#include <BECore/Math/Quat.h>
#include <BECore/Math/Quatd.h>
#include <BECore/Math/Vec2.h>
#include <BECore/Math/Vec2d.h>
#include <BECore/Math/Vec3.h>
#include <BECore/Math/Vec3d.h>
#include <BECore/Math/Vec4.h>
#include <BECore/Math/Vec4d.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Reflection/DataAccessor.h>
#include <BECore/Reflection/MathTypes.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Reflection/TypeDesc.h>
#include <BECore/TypeRegistryTest.h>
#include <BECore/UI/UIColor.h>
#include <BECore/Values/Context.h>
#include <BECore/Values/Value.h>
#include <Common/Printers.h>
#include <Physics/PhysicsVec3.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// No `Serialize`: its own `Ser::DataAccessor` is what saves it (as `UIEdges` and `UIColor` do)
    struct AccessorOnly {
        float value = 0.0f;
    };

    /// Same names, different underlying types: the width is part of what an enum is
    CORE_ENUM(DescNarrowElement, uint8_t, Fire, Water)
    CORE_ENUM(DescWideElement, int32_t, Fire, Water)
    CORE_ENUM(DescOtherNames, uint8_t, Fire, Ice)

}  // namespace BECore::Tests

namespace BECore::Ser {

    template <>
    struct DataAccessor<Tests::AccessorOnly> {
        static void Save(ISerializer& s, const Tests::AccessorOnly& value, StringView key) {
            s.WriteAttribute(key, value.value);
        }

        static bool Load(IDeserializer& d, Tests::AccessorOnly& value, StringView key) {
            return d.ReadAttribute(key, value.value);
        }
    };

}  // namespace BECore::Ser

namespace BECore::Tests {

    using RegistryTestData::RegInner;
    using RegistryTestData::RegMode;
    using RegistryTestData::RegNode;

    // Scalars
    static_assert(DescribeType<bool>().kind == TypeKind::Bool);
    static_assert(DescribeType<int8_t>().kind == TypeKind::Int8);
    static_assert(DescribeType<int16_t>().kind == TypeKind::Int16);
    static_assert(DescribeType<int32_t>().kind == TypeKind::Int32);
    static_assert(DescribeType<int64_t>().kind == TypeKind::Int64);
    static_assert(DescribeType<uint8_t>().kind == TypeKind::UInt8);
    static_assert(DescribeType<uint16_t>().kind == TypeKind::UInt16);
    static_assert(DescribeType<uint32_t>().kind == TypeKind::UInt32);
    static_assert(DescribeType<uint64_t>().kind == TypeKind::UInt64);
    static_assert(DescribeType<float>().kind == TypeKind::Float);
    static_assert(DescribeType<double>().kind == TypeKind::Double);
    static_assert(&DescribeType<int32_t>() == &DescribeType<const int32_t>());

    // Text
    static_assert(DescribeType<String>().kind == TypeKind::String);
    static_assert(DescribeType<String>().capacity == 0);
    static_assert(DescribeType<PoolString>().kind == TypeKind::String);
    static_assert(DescribeType<FixedString<8, false>>().kind == TypeKind::String);
    static_assert(DescribeType<FixedString<8, false>>().capacity == 8);
    static_assert(DescribeType<FixedString<8>>().capacity == 0);

    // Enum
    static_assert(DescribeType<RegMode>().kind == TypeKind::Enum);
    static_assert(DescribeType<RegMode>().names.size() == 3);
    static_assert(DescribeType<RegMode>().names[0] == "Off");
    static_assert(DescribeType<RegMode>().names[2] == "Auto");
    static_assert(DescribeType<RegMode>().enumBytes == sizeof(RegMode));
    static_assert(DescribeType<DescWideElement>().enumBytes == sizeof(int32_t));
    static_assert(DescribeType<int32_t>().enumBytes == 0 && DescribeType<String>().enumBytes == 0 && DescribeType<RegInner>().enumBytes == 0);

    // Lists
    static_assert(DescribeType<Vector<int32_t>>().kind == TypeKind::List);
    static_assert(DescribeType<Vector<int32_t>>().resizable);
    static_assert(DescribeType<Vector<int32_t>>().capacity == 0);
    static_assert(DescribeType<Vector<int32_t>>().element == &DescribeType<int32_t>());
    static_assert(DescribeType<SmallVector<float, 4>>().resizable);
    static_assert(DescribeType<SmallVector<float, 4>>().capacity == 0);
    static_assert(DescribeType<SmallVector<float, 4>>().element->kind == TypeKind::Float);
    static_assert(DescribeType<FixedVector<int32_t, 3>>().resizable);
    static_assert(DescribeType<FixedVector<int32_t, 3>>().capacity == 3);
    static_assert(DescribeType<Array<uint8_t, 2>>().kind == TypeKind::List);
    static_assert(!DescribeType<Array<uint8_t, 2>>().resizable);
    static_assert(DescribeType<Array<uint8_t, 2>>().capacity == 2);

    // Maps
    static_assert(DescribeType<HashMap<String, int32_t>>().kind == TypeKind::Map);
    static_assert(DescribeType<HashMap<String, int32_t>>().key->kind == TypeKind::String);
    static_assert(DescribeType<HashMap<String, int32_t>>().element->kind == TypeKind::Int32);
    static_assert(DescribeType<HashMap<String, int32_t>>().capacity == 0);
    static_assert(DescribeType<FixedHashMap<int32_t, String, 4, 5, false>>().capacity == 4);
    static_assert(DescribeType<FixedHashMap<int32_t, String, 4, 5, true>>().capacity == 0);
    static_assert(DescribeType<Map<int32_t, String>>().key->kind == TypeKind::Int32);
    static_assert(DescribeType<Map<int32_t, String>>().element->kind == TypeKind::String);

    // Optional, pair, variant
    static_assert(DescribeType<Optional<double>>().kind == TypeKind::Optional);
    static_assert(DescribeType<Optional<double>>().element->kind == TypeKind::Double);
    static_assert(DescribeType<Pair<int32_t, String>>().kind == TypeKind::Pair);
    static_assert(DescribeType<Pair<int32_t, String>>().key->kind == TypeKind::Int32);
    static_assert(DescribeType<Pair<int32_t, String>>().element->kind == TypeKind::String);
    static_assert(DescribeType<Variant<int32_t, String, std::monostate>>().kind == TypeKind::Variant);
    static_assert(DescribeType<Variant<int32_t, String, std::monostate>>().alternatives.size() == 3);
    static_assert(DescribeType<Variant<int32_t, String, std::monostate>>().alternatives[0]->kind == TypeKind::Int32);
    static_assert(DescribeType<Variant<int32_t, String, std::monostate>>().alternatives[1]->kind == TypeKind::String);
    static_assert(DescribeType<Variant<int32_t, String, std::monostate>>().alternatives[2]->kind == TypeKind::Void);

    // Objects and pointers have their class on the descriptor as a function: the type's own generated code may be elsewhere
    static_assert(DescribeType<RegInner>().kind == TypeKind::Object);
    static_assert(DescribeType<RegInner>().objectMeta != nullptr);
    static_assert(DescribeType<IntrusivePtr<RegNode>>().kind == TypeKind::Pointer);
    static_assert(DescribeType<Vector<IntrusivePtr<RegNode>>>().element->kind == TypeKind::Pointer);

    // A type with a Serialize / Deserialize pair that is no reflected class
    static_assert(DescribeType<Vec2>().kind == TypeKind::Opaque);
    static_assert(DescribeType<Vec2>().objectMeta == nullptr);
    static_assert(DescribeType<AccessorOnly>().kind == TypeKind::Opaque);
    static_assert(DescribeType<AccessorOnly>().objectMeta == nullptr);
    static_assert(DescribeType<ContextDecl>().kind == TypeKind::Opaque);

    // A signature type
    static_assert(DescribeSignatureType<void>().kind == TypeKind::Void);
    static_assert(DescribeSignatureType<const String&>().kind == TypeKind::String);
    static_assert(DescribeSignatureType<Vector<int32_t>&>().kind == TypeKind::List);
    static_assert(DescribeSignatureType<int32_t*>().kind == TypeKind::Unknown);
    static_assert(DescribeSignatureType<IDeserializer&>().kind == TypeKind::Unknown);

    namespace {

        /// TypeDesc covers exactly the types Ser::DataAccessor does
        template <typename... Ts>
        constexpr bool AgreeWithAccessor() {
            return ((Describable<Ts> == Ser::HasDataAccessor<Ts>) && ...);
        }

        static_assert(AgreeWithAccessor<bool, int8_t, uint64_t, float, double, String, FixedString<8>, FixedString<8, false>, PoolString, RegMode, RegInner, Vec2, AccessorOnly, Vector<int32_t>,
                                        SmallVector<int32_t, 2>, FixedVector<int32_t, 2>, Array<int32_t, 2>, HashMap<String, int32_t>, HashMap<int32_t, String>, FixedHashMap<String, int32_t, 4>,
                                        Map<String, int32_t>, Optional<int32_t>, Pair<int32_t, String>, Variant<int32_t, float>, std::monostate, IntrusivePtr<RegNode>, Vector<IntrusivePtr<RegNode>>,
                                        Value<float>, Value<Vec3>, ContextDecl>());

        // The aliases ReflectionAliasesTest lists as having no accessor
        static_assert(AgreeWithAccessor<FlatMap<String, int32_t>, FlatSet<int32_t>, Span<int32_t>, UniquePtr<int32_t>, HashSet<int32_t>, Set<int32_t>, Tuple<int32_t, float>, int32_t*, void*>());
        static_assert(!Describable<FlatMap<String, int32_t>>);
        static_assert(!Describable<int32_t*>);

        // A TextView keeps no text: a temporary that owns its text is refused, what outlives the statement is not
        template <typename... TTexts>
        constexpr bool NoViewOf() {
            return (!std::is_constructible_v<TextView, TTexts> && ...);
        }

        template <typename... TTexts>
        constexpr bool ViewOf() {
            return (std::is_constructible_v<TextView, TTexts> && ...);
        }

        static_assert(NoViewOf<String, const String, ArenaString, const ArenaString, FixedString<8>, const FixedString<8, false>, Path>());
        static_assert(
            ViewOf<String&, const String&, ArenaString&, const FixedString<8>&, const Path&, StringView, const StringView, StringView&, const char*, const char (&)[4], TextView, const TextView>());

        template <typename A, typename B>
        bool SameAs() {
            return SameType(DescribeType<A>(), DescribeType<B>());
        }

        uint64_t HashOf(StringView name) {
            return StringUtils::GetHash(name);
        }

    }  // namespace

    TEST(TypeDescTest, CompileTimeChecks) {
        SUCCEED() << "The static_asserts at the top of this file are the check";
    }

    TEST(TypeDescTest, ObjectIsNamedByItsClass) {
        const TypeDesc& desc = DescribeType<RegInner>();
        EXPECT_EQ(desc.ObjectName(), "RegInner");
        EXPECT_EQ(desc.ObjectHash(), HashOf("RegInner"));
    }

    TEST(TypeDescTest, PointerIsNamedByItsPointee) {
        const TypeDesc& desc = DescribeType<IntrusivePtr<RegNode>>();
        EXPECT_EQ(desc.ObjectName(), "RegNode");
        EXPECT_EQ(desc.ObjectHash(), HashOf("RegNode"));
    }

    TEST(TypeDescTest, OpaqueAndScalarsHaveNoClass) {
        EXPECT_EQ(DescribeType<Vec2>().ObjectName(), "");
        EXPECT_EQ(DescribeType<int32_t>().ObjectHash(), 0U);
    }

    TEST(TypeDescTest, SameTypeComparesStructure) {
        EXPECT_TRUE((SameAs<Vector<int32_t>, Vector<int32_t>>()));
        EXPECT_FALSE((SameAs<Vector<int32_t>, Vector<float>>()));
        EXPECT_TRUE((SameAs<Vector<int32_t>, SmallVector<int32_t, 2>>())) << "a SmallVector grows like a Vector: the schema does not tell them apart";
        EXPECT_FALSE((SameAs<Vector<int32_t>, FixedVector<int32_t, 2>>()));
        EXPECT_FALSE((SameAs<Array<int32_t, 2>, Array<int32_t, 3>>()));
        EXPECT_TRUE((SameAs<Map<String, Vector<int32_t>>, Map<String, Vector<int32_t>>>()));
        EXPECT_FALSE((SameAs<Map<String, Vector<int32_t>>, Map<String, Vector<float>>>()));
        EXPECT_FALSE((SameAs<Map<String, int32_t>, Map<int32_t, int32_t>>()));
        EXPECT_FALSE((SameAs<Variant<int32_t, float>, Variant<float, int32_t>>()));
        EXPECT_FALSE((SameAs<RegInner, RegNode>()));
    }

    TEST(TypeDescTest, ArenaTextAndListsAreDescribedLikeTheirHeapTwins) {
        EXPECT_TRUE((SameAs<ArenaString, String>()));
        EXPECT_TRUE((SameAs<ArenaVector<ArenaString>, Vector<String>>()));
        EXPECT_TRUE((SameAs<ArenaVector<uint32_t>, Vector<uint32_t>>()));
        EXPECT_TRUE((SameAs<Optional<ArenaString>, Optional<String>>()));
        EXPECT_TRUE((SameAs<Optional<ArenaVector<ArenaString>>, Optional<Vector<String>>>()));
        EXPECT_TRUE((SameAs<ArenaVector<PoolString>, Vector<PoolString>>()));
        EXPECT_FALSE((SameAs<ArenaVector<ArenaString>, Vector<int32_t>>()));
        EXPECT_EQ(DescribeType<ArenaString>().kind, TypeKind::String);
        EXPECT_EQ(DescribeType<ArenaVector<uint32_t>>().kind, TypeKind::List);
        EXPECT_TRUE(DescribeType<ArenaVector<uint32_t>>().resizable);
    }

    TEST(TypeDescTest, ATextViewIsDescribedAsAString) {
        EXPECT_EQ(DescribeType<TextView>().kind, TypeKind::String);
        EXPECT_EQ(DescribeType<ArenaVector<TextView>>().element->kind, TypeKind::String);
        EXPECT_TRUE(Ser::HasDataAccessor<TextView>);
        EXPECT_TRUE((SameAs<Optional<ArenaVector<TextView>>, Optional<Vector<String>>>()));
    }

    TEST(TypeDescTest, EnumIdentityIsItsNamesAndItsSize) {
        EXPECT_TRUE((SameAs<DescNarrowElement, DescNarrowElement>()));
        EXPECT_TRUE((SameAs<DescNarrowElement, const DescNarrowElement>()));
        EXPECT_FALSE((SameAs<DescNarrowElement, DescWideElement>())) << "the same names over another underlying type";
        EXPECT_FALSE((SameAs<DescNarrowElement, DescOtherNames>()));
        EXPECT_FALSE((SameAs<Vector<DescNarrowElement>, Vector<DescWideElement>>()));
        EXPECT_EQ(DescribeType<DescNarrowElement>().enumBytes, 1U);
        EXPECT_EQ(DescribeType<DescWideElement>().enumBytes, 4U);
    }

    namespace {

        template <typename... Ts>
        constexpr bool AllOpaque() {
            return ((DescribeType<Ts>().kind == TypeKind::Opaque && DescribeType<Ts>().opaqueSize == sizeof(Ts) && DescribeType<Ts>().opaqueHash != 0) && ...);
        }

        static_assert(AllOpaque<Vec2, IVec2, Vec3, Vec4, Quat, Rect, Color, AccessorOnly, Vec2d, Vec3d, Vec4d, Quatd, Mat4d>());
        static_assert(DescribeType<int32_t>().opaqueHash == 0 && DescribeType<RegInner>().opaqueHash == 0);

        template <typename A, typename Other>
        void ExpectDifferent() {
            EXPECT_FALSE((SameAs<A, Other>())) << "an opaque type is a type of its own";
            EXPECT_FALSE((SameAs<Vector<A>, Vector<Other>>()));
        }

        template <typename A, typename... Others>
        void ExpectDifferentFromAll() {
            EXPECT_TRUE((SameAs<A, A>()));
            EXPECT_TRUE((SameAs<Vector<A>, Vector<A>>()));
            EXPECT_TRUE(SameType(*DescribeType<Vector<A>>().element, DescribeType<A>())) << "reached through a list element";
            EXPECT_TRUE(SameType(*DescribeType<Optional<A>>().element, DescribeType<A>()));
            ((std::is_same_v<A, Others> ? void() : ExpectDifferent<A, Others>()), ...);
        }

        /// Every type of the list against all the others, the float math types and their double twins among them
        template <typename... Ts>
        void ExpectEachDifferentFromTheRest() {
            (ExpectDifferentFromAll<Ts, Ts...>(), ...);
        }

    }  // namespace

    TEST(TypeDescTest, EveryOpaqueEngineTypeIsATypeOfItsOwn) {
        ExpectEachDifferentFromTheRest<Vec2, IVec2, Vec3, Vec4, Quat, Rect, Color, AccessorOnly, Vec2d, Vec3d, Vec4d, Quatd, Mat4d>();
    }

    TEST(TypeDescTest, ADerivedTypeIsAMathValueOnlyWhenItSaysSo) {
        EXPECT_EQ(MathTypeOf(DescribeType<PhysicsVec3>()), MathType::Vec3);
        EXPECT_FALSE((SameAs<PhysicsVec3, Vec3>()));
        // A whole write of a Color would leave the theme token to overwrite it
        EXPECT_EQ(MathTypeOf(DescribeType<UIColor>()), std::nullopt);
    }

    namespace {

        /// Says it is a `Vec3d` to code that works by name
        struct NamedVec3d : Vec3d {
            using MathBase = Vec3d;
        };

        /// Derives from `Vec3d` and says nothing
        struct SilentVec3d : Vec3d {};

        template <typename T>
        void ExpectSchemaName(StringView name) {
            const Optional<StringView> found = SchemaMathNameOf(DescribeType<T>());
            ASSERT_TRUE(found.has_value()) << String(name).c_str();
            EXPECT_EQ(*found, name);
        }

    }  // namespace

    TEST(TypeDescTest, TheDoubleMathTypesAreMathValuesAndMat4dIsOnlyASchemaName) {
        EXPECT_EQ(MathTypeOf(DescribeType<Vec2d>()), MathType::Vec2d);
        EXPECT_EQ(MathTypeOf(DescribeType<Vec3d>()), MathType::Vec3d);
        EXPECT_EQ(MathTypeOf(DescribeType<Vec4d>()), MathType::Vec4d);
        EXPECT_EQ(MathTypeOf(DescribeType<Quatd>()), MathType::Quatd);
        EXPECT_EQ(MathTypeOf(DescribeType<Mat4d>()), std::nullopt);

        ExpectSchemaName<Vec2>("Vec2");
        ExpectSchemaName<Color>("Color");
        ExpectSchemaName<Vec3d>("Vec3d");
        ExpectSchemaName<Mat4d>("Mat4d");
        EXPECT_FALSE(SchemaMathNameOf(DescribeType<float>()).has_value());
        EXPECT_FALSE(SchemaMathNameOf(DescribeType<UIColor>()).has_value());
    }

    TEST(TypeDescTest, ADerivedDoubleTypeIsAMathValueOnlyWhenItSaysSo) {
        EXPECT_EQ(MathTypeOf(DescribeType<NamedVec3d>()), MathType::Vec3d);
        EXPECT_FALSE((SameAs<NamedVec3d, Vec3d>()));
        EXPECT_EQ(MathTypeOf(DescribeType<SilentVec3d>()), std::nullopt);
        EXPECT_FALSE(SchemaMathNameOf(DescribeType<SilentVec3d>()).has_value());
    }

    TEST(TypeDescTest, AnOpaqueTypeKeepsItsNameForMessages) {
        EXPECT_NE(DescribeType<Vec2>().opaqueName.find("Vec2"), StringView::npos);
        EXPECT_NE(DescribeType<Vec3>().opaqueName.find("Vec3"), StringView::npos);
        EXPECT_EQ(DescribeType<Vec3>().opaqueHash, StringUtils::GetHash(DescribeType<Vec3>().opaqueName));
        EXPECT_TRUE(DescribeType<int32_t>().opaqueName.empty());
    }

    TEST(TypeDescTest, AValueFieldIsOfKindValueWithItsTypeAsElement) {
        constexpr const TypeDesc& desc = DescribeType<Value<int32_t>>();
        EXPECT_EQ(desc.kind, TypeKind::Value);
        ASSERT_NE(desc.element, nullptr);
        EXPECT_EQ(desc.element->kind, TypeKind::Int32);
        EXPECT_EQ(DescribeType<Value<Vec3>>().element->kind, TypeKind::Opaque);
        EXPECT_EQ(TypeKindName(TypeKind::Value), "value");
    }

    TEST(TypeDescTest, AValueFieldKeepsTheOpaqueIdentityOfItsClass) {
        const TypeDesc& desc = DescribeType<Value<float>>();
        EXPECT_EQ(desc.opaqueSize, sizeof(Value<float>));
        EXPECT_NE(desc.opaqueHash, 0U);
        EXPECT_NE(desc.opaqueName.find("Value"), StringView::npos);
        EXPECT_EQ(desc.opaqueHash, StringUtils::GetHash(desc.opaqueName));
    }

    TEST(TypeDescTest, TheTypesOfValueFieldsAreToldApart) {
        EXPECT_TRUE((SameAs<Value<float>, Value<float>>()));
        EXPECT_FALSE((SameAs<Value<float>, Value<double>>()));
        EXPECT_FALSE((SameAs<Value<Vec2>, Value<Vec3>>()));
        EXPECT_FALSE((SameAs<Value<float>, float>()));
        EXPECT_FALSE((SameAs<Vector<Value<Vec2>>, Vector<Value<Vec3>>>()));
    }

    TEST(TypeDescTest, AnOpaqueIdentityIsTheSameInACopy) {
        const TypeDesc copy = DescribeType<Vec3>();
        EXPECT_NE(&copy, &DescribeType<Vec3>());
        EXPECT_TRUE(SameType(copy, DescribeType<Vec3>()));
        EXPECT_FALSE(SameType(copy, DescribeType<Vec4>()));
    }

    TEST(TypeDescTest, OnlyAPoolStringInterns) {
        static_assert(DescribeType<PoolString>().interns);
        static_assert(DescribeType<Vector<PoolString>>().element->interns);
        static_assert(DescribeType<Map<int32_t, PoolString>>().element->interns);
        static_assert(!DescribeType<Vector<PoolString>>().interns);
        static_assert(!DescribeType<String>().interns);
        static_assert(!DescribeType<FixedString<8>>().interns);
        static_assert(!DescribeType<FixedString<8, false>>().interns);
        static_assert(!DescribeType<int32_t>().interns);
        EXPECT_FALSE((SameAs<PoolString, String>())) << "a field that interns is not one that does not";
        EXPECT_FALSE((SameAs<Vector<PoolString>, Vector<String>>()));
        EXPECT_TRUE((SameAs<Vector<PoolString>, Vector<PoolString>>()));
    }

    TEST(TypeDescTest, SameTypeDoesNotCompareAddresses) {
        // A copy lives at another address, as a second shared library's inline variable would
        using Mixed = Variant<int32_t, Vector<String>>;
        const TypeDesc copy = DescribeType<Mixed>();
        EXPECT_NE(&copy, &DescribeType<Mixed>());
        EXPECT_TRUE(SameType(copy, DescribeType<Mixed>()));
    }

    TEST(TypeDescTest, KindNamesAreTheSchemaWords) {
        EXPECT_EQ(TypeKindName(TypeKind::Int32), "int32");
        EXPECT_EQ(TypeKindName(TypeKind::UInt64), "uint64");
        EXPECT_EQ(TypeKindName(TypeKind::String), "string");
        EXPECT_EQ(TypeKindName(TypeKind::List), "list");
        EXPECT_EQ(TypeKindName(TypeKind::Map), "map");
        for (const TypeKind first : EnumUtils<TypeKind>::Values()) {
            EXPECT_FALSE(TypeKindName(first).empty());
            for (const TypeKind second : EnumUtils<TypeKind>::Values()) {
                if (first != second) {
                    EXPECT_NE(TypeKindName(first), TypeKindName(second));
                }
            }
        }
    }

    TEST(TypeDescTest, ListsSayTheSizeOfTheirElement) {
        EXPECT_EQ((DescribeType<Array<Vec3, 4>>().elementSize), sizeof(Vec3));
        EXPECT_EQ((DescribeType<Vector<Vec3>>().elementSize), sizeof(Vec3));
        EXPECT_EQ((DescribeType<SmallVector<int32_t, 4>>().elementSize), sizeof(int32_t));
        EXPECT_EQ((DescribeType<FixedVector<float, 8>>().elementSize), sizeof(float));
        EXPECT_EQ((DescribeType<Array<bool, 3>>().elementSize), sizeof(bool));
        EXPECT_EQ((DescribeType<Vector<RegMode>>().elementSize), sizeof(RegMode));
        EXPECT_EQ((DescribeType<Array<DescWideElement, 2>>().elementSize), sizeof(DescWideElement));
        EXPECT_EQ((DescribeType<Vector<RegInner>>().elementSize), sizeof(RegInner));
        EXPECT_EQ((DescribeType<Vector<Vector<int32_t>>>().elementSize), sizeof(Vector<int32_t>));
    }

    TEST(TypeDescTest, OnlyListsHaveAnElementSize) {
        EXPECT_EQ(DescribeType<int32_t>().elementSize, 0U);
        EXPECT_EQ(DescribeType<RegMode>().elementSize, 0U);
        EXPECT_EQ(DescribeType<RegInner>().elementSize, 0U);
        EXPECT_EQ(DescribeType<String>().elementSize, 0U);
        EXPECT_EQ(DescribeType<Vec3>().elementSize, 0U);
        EXPECT_EQ((DescribeType<Map<String, int32_t>>().elementSize), 0U);
        EXPECT_EQ((DescribeType<Optional<int32_t>>().elementSize), 0U);
    }

    TEST(TypeDescTest, SameTypeDoesNotCompareTheElementSize) {
        TypeDesc other = DescribeType<Vector<int32_t>>();
        other.elementSize += 8;
        EXPECT_TRUE(SameType(DescribeType<Vector<int32_t>>(), other));
    }

    TEST(TypeDescTest, NestedContainersAreDescribedToTheLeaf) {
        using Nested = HashMap<String, Vector<Optional<RegMode>>>;
        const TypeDesc& desc = DescribeType<Nested>();
        ASSERT_NE(desc.element, nullptr);
        ASSERT_NE(desc.element->element, nullptr);
        ASSERT_NE(desc.element->element->element, nullptr);
        EXPECT_EQ(desc.element->kind, TypeKind::List);
        EXPECT_EQ(desc.element->element->kind, TypeKind::Optional);
        EXPECT_EQ(desc.element->element->element->kind, TypeKind::Enum);
    }

}  // namespace BECore::Tests
