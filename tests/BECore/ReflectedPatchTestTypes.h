#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/PoolString/StaticPoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/RefCounted/New.h>
#include <BECore/RefCounted/RefCounted.h>
#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/Reflection/TextView.h>
#include <BECore/Reflection/TypeTraits.h>
#include <BECore/Scene/SceneView.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstdint>
#include <variant>

namespace BECore::Tests::ReflectedPatchData {

    // Reflected test data of ReflectedDiffTest and ReflectedPatchApplyTest; ReflectedDiffTest.cpp alone includes the .gen.hpp

    CORE_ENUM(PatchMode, uint8_t, Off, On, Auto)

    struct PatchInner {
        BE_CLASS(PatchInner)

        BE_REFLECT_FIELD int32_t count = 1;
        BE_REFLECT_FIELD String note;
        /// No field of the reflection
        int32_t unmarked = 0;
    };

    class PatchShape : public RefCounted {
        BE_CLASS(PatchShape, FACTORY_BASE, ELEMENT = shape)
    public:
        BE_REFLECT_FIELD int32_t id = 0;
        /// No field of the reflection
        int32_t unmarked = 0;
    };

    class PatchCircle : public PatchShape {
        BE_CLASS(PatchCircle)
    public:
        BE_REFLECT_FIELD float radius = 1.0f;
    };

    class PatchBox : public PatchShape {
        BE_CLASS(PatchBox)
    public:
        BE_REFLECT_FIELD float side = 1.0f;
        BE_REFLECT_FIELD String label;
    };

    /// A recursive tree through a pointer with no factory
    class PatchNode : public RefCounted {
        BE_CLASS(PatchNode)
    public:
        BE_REFLECT_FIELD int32_t value = 0;
        BE_REFLECT_FIELD IntrusivePtr<PatchNode> next;
    };

    struct PatchParent {
        BE_CLASS(PatchParent)

        BE_REFLECT_FIELD int32_t level = 1;
    };

    struct PatchFixture : PatchParent {
        BE_CLASS(PatchFixture)

        BE_REFLECT_FIELD int32_t number = 0;
        BE_REFLECT_FIELD bool flag = false;
        BE_REFLECT_FIELD float ratio = 0.0f;
        BE_REFLECT_FIELD double precise = 0.0;
        BE_REFLECT_FIELD uint64_t wide = 0;
        BE_REFLECT_FIELD String text;
        BE_REFLECT_FIELD PoolString tag;
        BE_REFLECT_FIELD PatchMode mode = PatchMode::Off;
        BE_REFLECT_FIELD PatchInner inner;
        BE_REFLECT_FIELD Vector<int32_t> numbers;
        BE_REFLECT_FIELD Vector<PatchInner> inners;
        BE_REFLECT_FIELD FixedVector<int32_t, 3> slots;
        BE_REFLECT_FIELD Array<int32_t, 3> triple{};
        BE_REFLECT_FIELD HashMap<PoolString, int32_t> scores;
        BE_REFLECT_FIELD HashMap<String, PatchInner> byName;
        BE_REFLECT_FIELD Map<int32_t, String> labels;
        BE_REFLECT_FIELD FixedHashMap<int32_t, int32_t, 3, 4, false> few;
        BE_REFLECT_FIELD Optional<PatchInner> extra;
        BE_REFLECT_FIELD Optional<int32_t> limit;
        BE_REFLECT_FIELD Optional<Vector<int32_t>> maybeList;
        BE_REFLECT_FIELD Pair<int32_t, PatchInner> couple;
        BE_REFLECT_FIELD Variant<std::monostate, int32_t, PatchInner> choice;
        BE_REFLECT_FIELD IntrusivePtr<PatchShape> shape;
        BE_REFLECT_FIELD Vector<IntrusivePtr<PatchShape>> shapes;
        BE_REFLECT_FIELD IntrusivePtr<PatchNode> tree;
        BE_REFLECT_FIELD Vector<IntrusivePtr<PatchNode>> nodes;
        /// A list with a hand-written accessor
        BE_REFLECT_FIELD Vector<SceneViewVariant> views;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(hidden) int32_t secret = 0;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(readonly) int32_t stamp = 0;
        /// No field of the reflection
        int32_t unmarked = 0;
    };

    inline IntrusivePtr<PatchCircle> MakePatchCircle(float radius) {
        IntrusivePtr<PatchCircle> circle = New<PatchCircle>();
        circle->radius = radius;
        return circle;
    }

    /// A tree of @p length nodes, one under another
    inline IntrusivePtr<PatchNode> MakePatchChain(int32_t length) {
        IntrusivePtr<PatchNode> head;
        for (int32_t i = 0; i < length; ++i) {
            IntrusivePtr<PatchNode> node = New<PatchNode>();
            node->next = head;
            head = node;
        }
        return head;
    }

    /// Every field holds something; two calls share no object
    inline PatchFixture MakeFilledPatchFixture() {
        PatchFixture fixture;
        fixture.numbers = {1, 2, 3};
        fixture.inners.resize(2);
        fixture.slots = {1, 2, 3};
        fixture.triple = {4, 5, 6};
        fixture.scores.emplace("a"_intern, 1);
        fixture.scores.emplace("b"_intern, 2);
        fixture.byName.emplace("x", PatchInner{});
        fixture.labels.emplace(2, "two");
        fixture.few.insert({1, 10});
        fixture.few.insert({2, 20});
        fixture.few.insert({3, 30});
        fixture.extra = PatchInner{};
        fixture.limit = 5;
        fixture.maybeList = Vector<int32_t>{1};
        fixture.choice = PatchInner{};
        fixture.shape = MakePatchCircle(2.0f);
        fixture.shapes.push_back(MakePatchCircle(3.0f));
        fixture.tree = MakePatchChain(2);
        fixture.views.resize(1);
        fixture.views[0].width = 10.0f;
        fixture.views[0].height = 10.0f;
        return fixture;
    }

    struct PatchViewItem {
        BE_CLASS(PatchViewItem)

        BE_REFLECT_FIELD TextView label;
        BE_REFLECT_FIELD int32_t size = 0;
    };

    /// Holds texts that are written and never read back
    struct PatchViews {
        BE_CLASS(PatchViews)

        BE_REFLECT_FIELD TextView title;
        BE_REFLECT_FIELD Vector<PatchViewItem> items;
    };

}  // namespace BECore::Tests::ReflectedPatchData
