// What ApplyPatch and InvertPatch (Reflection/Diff/ReflectedPatch.h) do to an object: the round trip of random pairs, what is left in place, what is refused.

#include <BECore/Random/Rng.h>
#include <BECore/RefCounted/New.h>
#include <BECore/ReflectedPatchTestTypes.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <Common/FreshText.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <bit>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using namespace ReflectedPatchData;

    namespace {

        constexpr uint64_t kPairs = 200;
        constexpr int32_t kManySteps = 60;
        constexpr int32_t kFewSteps = 4;

        /// Two seeds this far apart give streams with nothing in common
        constexpr uint64_t kOtherStream = 1'000'000;

        size_t Below(Rng& rng, size_t bound) {
            return rng.UniformInt<size_t>(0, bound - 1);
        }

        int32_t Small(Rng& rng) {
            return rng.UniformInt<int32_t>(-3, 3);
        }

        String Text(Rng& rng) {
            static constexpr StringView kPieces[] = {"a", "word", " ", "\n", "\r\n", "\r", "\t", "<", ">", "&", "&#10;", "\"", "'", "]]>", "\xD1\x8F", "\xE6\xBC\xA2"};
            String text;
            for (size_t i = Below(rng, 6); i > 0; --i) {
                const StringView piece = kPieces[Below(rng, std::size(kPieces))];
                text.append(piece.data(), piece.size());
            }
            return text;
        }

        /// A key: most are spelled by a path, one is not
        String Key(Rng& rng) {
            static constexpr StringView kKeys[] = {"a", "b", "x", "with space", "say \"hi\" \\", "\xD0\xBA\xD0\xBB\xD1\x8E\xD1\x87", "", "two\nlines"};
            return String(kKeys[Below(rng, std::size(kKeys))]);
        }

        float Float(Rng& rng) {
            switch (Below(rng, 4)) {
                case 0:
                    return std::numeric_limits<float>::quiet_NaN();
                case 1:
                    return -std::numeric_limits<float>::infinity();
                case 2:
                    return static_cast<float>(Small(rng)) / 7.0f;
                default:
                    return std::bit_cast<float>(rng.Next32());
            }
        }

        PatchInner Inner(Rng& rng) {
            PatchInner inner;
            inner.count = Small(rng);
            inner.note = Text(rng);
            return inner;
        }

        IntrusivePtr<PatchShape> Shape(Rng& rng) {
            switch (Below(rng, 3)) {
                case 0:
                    return {};
                case 1:
                    return MakePatchCircle(Float(rng));
                default: {
                    IntrusivePtr<PatchBox> box = New<PatchBox>();
                    box->label = Text(rng);
                    return box;
                }
            }
        }

        IntrusivePtr<PatchNode> Node(Rng& rng) {
            if (rng.Chance(0.2)) {
                return {};
            }
            IntrusivePtr<PatchNode> node = MakePatchChain(rng.UniformInt<int32_t>(1, 3));
            node->value = Small(rng);
            return node;
        }

        /// Inserts, removes or replaces one element, within @p capacity
        template <typename List, typename TMake>
        void ChangeList(Rng& rng, List& list, TMake make, size_t capacity = std::numeric_limits<size_t>::max()) {
            const size_t what = Below(rng, 3);
            if (list.empty() || (what == 0 && list.size() < capacity)) {
                list.insert(list.begin() + Below(rng, list.size() + 1), make(rng));
            } else if (what == 1) {
                list.erase(list.begin() + Below(rng, list.size()));
            } else {
                list[Below(rng, list.size())] = make(rng);
            }
        }

        template <typename Map, typename K, typename V>
        void ChangeMap(Rng& rng, Map& map, K key, V value, size_t capacity = std::numeric_limits<size_t>::max()) {
            const auto found = map.find(key);
            if (found == map.end()) {
                if (map.size() < capacity) {
                    map.insert({std::move(key), std::move(value)});
                }
            } else if (rng.Chance(0.5)) {
                map.erase(found);
            } else {
                found->second = std::move(value);
            }
        }

        template <typename T, typename TMake>
        void ChangeOptional(Rng& rng, Optional<T>& optional, TMake make) {
            if (optional.has_value() && rng.Chance(0.3)) {
                optional.reset();
            } else {
                optional = make(rng);
            }
        }

        using Mutation = void (*)(PatchFixture& fixture, Rng& rng);

        constexpr Mutation kMutations[] = {
            [](PatchFixture& f, Rng& r) { f.level = Small(r); },
            [](PatchFixture& f, Rng& r) { f.number = r.UniformInt<int32_t>(std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max()); },
            [](PatchFixture& f, Rng& r) { f.flag = r.Chance(0.5); },
            [](PatchFixture& f, Rng& r) { f.ratio = Float(r); },
            [](PatchFixture& f, Rng& r) { f.precise = std::bit_cast<double>(r.Next64()); },
            [](PatchFixture& f, Rng& r) { f.wide = r.Next64(); },
            [](PatchFixture& f, Rng& r) { f.text = Text(r); },
            [](PatchFixture& f, Rng& r) { f.tag = PoolString::Intern(StringView(Key(r))); },
            [](PatchFixture& f, Rng& r) { f.mode = static_cast<PatchMode>(Below(r, 3)); },
            [](PatchFixture& f, Rng& r) { f.inner = Inner(r); },
            [](PatchFixture& f, Rng& r) { ChangeList(r, f.numbers, Small); },
            [](PatchFixture& f, Rng& r) { ChangeList(r, f.inners, Inner); },
            [](PatchFixture& f, Rng& r) { ChangeList(r, f.slots, Small, f.slots.max_size()); },
            [](PatchFixture& f, Rng& r) { f.triple[Below(r, f.triple.size())] = Small(r); },
            [](PatchFixture& f, Rng& r) { ChangeMap(r, f.scores, PoolString::Intern(StringView(Key(r))), Small(r)); },
            [](PatchFixture& f, Rng& r) { ChangeMap(r, f.byName, Key(r), Inner(r)); },
            [](PatchFixture& f, Rng& r) { ChangeMap(r, f.labels, Small(r), Text(r)); },
            [](PatchFixture& f, Rng& r) { ChangeMap(r, f.few, Small(r), Small(r), f.few.max_size()); },
            [](PatchFixture& f, Rng& r) { ChangeOptional(r, f.extra, Inner); },
            [](PatchFixture& f, Rng& r) { ChangeOptional(r, f.limit, Small); },
            [](PatchFixture& f, Rng& r) {
                if (f.maybeList.has_value() && r.Chance(0.8)) {
                    ChangeList(r, *f.maybeList, Small);
                } else {
                    ChangeOptional(r, f.maybeList, [](Rng&) { return Vector<int32_t>{}; });
                }
            },
            [](PatchFixture& f, Rng& r) { f.couple = {Small(r), Inner(r)}; },
            [](PatchFixture& f, Rng& r) { f.couple.second.note = Text(r); },
            [](PatchFixture& f, Rng& r) {
                switch (Below(r, 3)) {
                    case 0:
                        f.choice = std::monostate{};
                        break;
                    case 1:
                        f.choice = Small(r);
                        break;
                    default:
                        f.choice = Inner(r);
                        break;
                }
            },
            [](PatchFixture& f, Rng& r) { f.shape = Shape(r); },
            [](PatchFixture& f, Rng& r) {
                if (f.shape) {
                    f.shape->id = Small(r);
                }
            },
            [](PatchFixture& f, Rng& r) { ChangeList(r, f.shapes, Shape); },
            [](PatchFixture& f, Rng& r) {
                PatchNode* node = f.tree.Get();
                while (node != nullptr && node->next && r.Chance(0.6)) {
                    node = node->next.Get();
                }
                if (node == nullptr) {
                    f.tree = Node(r);
                } else if (r.Chance(0.5)) {
                    node->value = Small(r);
                } else {
                    node->next = Node(r);
                }
            },
            [](PatchFixture& f, Rng& r) { ChangeList(r, f.nodes, Node); },
            [](PatchFixture& f, Rng& r) {
                ChangeList(r, f.views, [](Rng& rng) {
                    SceneViewVariant view;
                    view.width = static_cast<float>(1 + Below(rng, 100));
                    view.height = view.width;
                    return view;
                });
            },
            [](PatchFixture& f, Rng& r) { f.secret = Small(r); },
            [](PatchFixture& f, Rng& r) { f.stamp = Small(r); },
        };

        void Mutate(PatchFixture& fixture, uint64_t seed, int32_t steps) {
            Rng rng(seed);
            for (int32_t i = 0; i < steps; ++i) {
                kMutations[Below(rng, std::size(kMutations))](fixture, rng);
            }
        }

        PatchFixture Random(uint64_t seed) {
            PatchFixture fixture = MakeFilledPatchFixture();
            Mutate(fixture, seed, kManySteps);
            return fixture;
        }

        ReflectedPatch ThroughXml(const ReflectedPatch& patch) {
            XmlSerializer writer;
            patch.Serialize(writer);
            XmlDeserializer reader;
            ReflectedPatch read;
            EXPECT_TRUE(reader.LoadFromString(writer.SaveToString()));
            read.Deserialize(reader);
            EXPECT_FALSE(reader.HasErrors());
            return read;
        }

        ReflectedPatchOp Op(PatchOpKind kind, StringView path, StringView after) {
            ReflectedPatchOp op;
            op.kind = kind;
            op.path = String(path);
            op.after = String(after);
            return op;
        }

        String Message(const std::expected<void, PatchError>& result) {
            return result.has_value() ? String() : result.error().message;
        }

        /// Applies @p patch followed by an op no fixture takes: the whole of it must be taken back
        void ExpectTakenBack(PatchFixture& object, const PatchFixture& asBefore, ReflectedPatch patch) {
            patch.ops.push_back(Op(PatchOpKind::Set, "nothing", "<root v=\"1\"/>"));

            const auto result = ApplyPatch(object, patch);

            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().op, patch.ops.size() - 1) << result.error().message.c_str();
            EXPECT_TRUE(ReflectedEquals(object, asBefore));
        }

        struct Refused {
            PatchErrorCode code;
            PatchOpKind kind;
            StringView path;
            StringView after;
        };

        constexpr StringView kSeven = "<root v=\"7\"/>";

        constexpr Refused kRefused[] = {
            {PatchErrorCode::BadPath, PatchOpKind::Set, "number..x", kSeven},
            {PatchErrorCode::BadPath, PatchOpKind::Set, "number.x", kSeven},
            {PatchErrorCode::BadPath, PatchOpKind::Set, "numbers.size", kSeven},
            {PatchErrorCode::BadPath, PatchOpKind::Set, "couple.third", kSeven},
            {PatchErrorCode::BadPath, PatchOpKind::Insert, "number", kSeven},
            {PatchErrorCode::BadPath, PatchOpKind::Insert, "inner.note", kSeven},
            {PatchErrorCode::BadPath, PatchOpKind::Insert, "labels[\"not a number\"]", kSeven},
            {PatchErrorCode::NotFound, PatchOpKind::Set, "nothing", kSeven},
            {PatchErrorCode::NotFound, PatchOpKind::Remove, "labels[9]", ""},
            {PatchErrorCode::NotFound, PatchOpKind::Set, "tree.next.next.value", kSeven},
            {PatchErrorCode::OutOfRange, PatchOpKind::Set, "numbers[3]", kSeven},
            {PatchErrorCode::OutOfRange, PatchOpKind::Insert, "numbers[4]", kSeven},
            {PatchErrorCode::OutOfRange, PatchOpKind::Remove, "numbers[3]", ""},
            {PatchErrorCode::KeyExists, PatchOpKind::Insert, "scores[\"a\"]", kSeven},
            {PatchErrorCode::Full, PatchOpKind::Insert, "few[9]", kSeven},
            {PatchErrorCode::Full, PatchOpKind::Insert, "slots[0]", kSeven},
            {PatchErrorCode::NotSupported, PatchOpKind::Insert, "triple[0]", kSeven},
            {PatchErrorCode::NotSupported, PatchOpKind::Remove, "triple[0]", ""},
            {PatchErrorCode::BadValue, PatchOpKind::Set, "number", ""},
            {PatchErrorCode::BadValue, PatchOpKind::Set, "number", "<root v=\"7\""},
            {PatchErrorCode::BadValue, PatchOpKind::Set, "mode", "<root v=\"Sideways\"/>"},
            {PatchErrorCode::BadValue, PatchOpKind::Set, "shape", "<root><v type=\"PatchTriangle\"/></root>"},
            {PatchErrorCode::BadValue, PatchOpKind::Insert, "shapes[0]", "<root><v type=\"PatchTriangle\"/></root>"},
            {PatchErrorCode::BadValue, PatchOpKind::Set, "slots", "<root><v><item value=\"1\"/><item value=\"2\"/><item value=\"3\"/><item value=\"4\"/></v></root>"},
        };

    }  // namespace

    TEST(ReflectedPatchTest, RandomPairsGoThereAndBack) {
        for (uint64_t seed = 0; seed < kPairs; ++seed) {
            SCOPED_TRACE(seed);
            const PatchFixture from = Random(seed);
            // Every other pair is a few edits apart, the rest have little in common
            PatchFixture to = Random(seed % 2 == 0 ? seed : seed + kOtherStream);
            if (seed % 2 == 0) {
                Mutate(to, seed + kOtherStream, kFewSteps);
            }
            const auto diff = ReflectedDiff(from, to);
            ASSERT_TRUE(diff.has_value()) << diff.error().message.c_str();
            ASSERT_EQ(diff->ops.empty(), ReflectedEquals(from, to));

            PatchFixture object = Random(seed);
            const auto there = ApplyPatch(object, *diff);
            ASSERT_TRUE(there.has_value()) << Message(there).c_str();
            ASSERT_TRUE(ReflectedEquals(object, to));

            const auto back = ApplyPatch(object, InvertPatch(*diff));
            ASSERT_TRUE(back.has_value()) << Message(back).c_str();
            ASSERT_TRUE(ReflectedEquals(object, from));

            const auto again = ApplyPatch(object, ThroughXml(*diff));
            ASSERT_TRUE(again.has_value()) << Message(again).c_str();
            ASSERT_TRUE(ReflectedEquals(object, to));

            PatchFixture refusing = Random(seed);
            ASSERT_NO_FATAL_FAILURE(ExpectTakenBack(refusing, from, *diff));
        }
    }

    TEST(ReflectedPatchTest, WhatThePatchDoesNotNameStaysWhereItWas) {
        const auto make = [] {
            PatchFixture fixture = MakeFilledPatchFixture();
            fixture.shapes = {MakePatchCircle(1.0f), MakePatchCircle(2.0f), MakePatchCircle(3.0f)};
            return fixture;
        };
        PatchFixture object = make();
        object.unmarked = 1;
        object.inner.unmarked = 2;
        object.shape->unmarked = 3;
        object.inners[1].unmarked = 4;
        const PatchShape* shape = object.shape.Get();
        const PatchShape* first = object.shapes[0].Get();
        const PatchShape* middle = object.shapes[1].Get();
        const PatchShape* last = object.shapes[2].Get();
        const PatchNode* node = object.tree->next.Get();

        PatchFixture to = make();
        to.inner.count = 9;
        to.shape->Cast<PatchCircle>()->radius = 9.0f;
        to.inners[1].count = 9;
        to.shapes.erase(to.shapes.begin() + 1);
        to.tree->next->value = 9;
        const ReflectedPatch patch = Require(ReflectedDiff(make(), to));

        // A refused patch puts back the very objects it had taken out
        ExpectTakenBack(object, make(), patch);
        ASSERT_EQ(object.shapes.size(), 3u);
        EXPECT_EQ(object.shapes[1].Get(), middle);
        EXPECT_EQ(object.shape.Get(), shape);

        const auto result = ApplyPatch(object, patch);
        ASSERT_TRUE(result.has_value()) << Message(result).c_str();
        ASSERT_TRUE(ReflectedEquals(object, to));
        EXPECT_EQ(object.shape.Get(), shape);
        ASSERT_EQ(object.shapes.size(), 2u);
        EXPECT_EQ(object.shapes[0].Get(), first);
        EXPECT_EQ(object.shapes[1].Get(), last);
        EXPECT_EQ(object.tree->next.Get(), node);
        EXPECT_EQ(object.unmarked, 1);
        EXPECT_EQ(object.inner.unmarked, 2);
        EXPECT_EQ(object.shape->unmarked, 3);
        EXPECT_EQ(object.inners[1].unmarked, 4);
    }

    TEST(ReflectedPatchTest, ARefusedOpLeavesTheObjectAsItWas) {
        const PatchFixture asBefore = MakeFilledPatchFixture();
        const String freshKey = FreshText("never a key");
        const String freshPath = Format("scores[\"{}\"]", freshKey);
        Vector<Refused> refusals(std::begin(kRefused), std::end(kRefused));
        refusals.push_back({PatchErrorCode::NotFound, PatchOpKind::Set, freshPath, kSeven});

        for (const Refused& refused : refusals) {
            SCOPED_TRACE(String(refused.path).c_str());
            PatchFixture object = MakeFilledPatchFixture();
            ReflectedPatch patch;
            patch.type = "PatchFixture";
            patch.ops.push_back(Op(PatchOpKind::Set, "number", kSeven));
            patch.ops.push_back(Op(refused.kind, refused.path, refused.after));

            const auto result = ApplyPatch(object, patch);

            ASSERT_FALSE(result.has_value());
            EXPECT_EQ(result.error().code, refused.code) << result.error().message.c_str();
            EXPECT_EQ(result.error().op, 1u);
            EXPECT_TRUE(ReflectedEquals(object, asBefore));
        }
        // A key that only a refused patch named never reaches the pool
        EXPECT_FALSE(PoolString::Find(StringView(freshKey)).has_value());
    }

    TEST(ReflectedPatchTest, AnObjectThePatchIsNotForIsRefused) {
        ReflectedPatch patch;
        patch.type = "PatchFixture";
        patch.ops.push_back(Op(PatchOpKind::Set, "number", kSeven));

        const PatchFixture constant;
        const auto onConst = ApplyPatch(constant, patch);
        ASSERT_FALSE(onConst.has_value());
        EXPECT_EQ(onConst.error().code, PatchErrorCode::ConstObject);
        EXPECT_EQ(constant.number, 0);

        PatchParent parent;
        const auto onOther = ApplyPatch(parent, patch);
        ASSERT_FALSE(onOther.has_value());
        EXPECT_EQ(onOther.error().code, PatchErrorCode::TypeMismatch);

        PatchViews views;
        patch.type = "PatchViews";
        patch.ops[0] = Op(PatchOpKind::Set, "title", kSeven);
        const auto onView = ApplyPatch(views, patch);
        ASSERT_FALSE(onView.has_value());
        EXPECT_EQ(onView.error().code, PatchErrorCode::NotSupported);

        PatchFixture empty;
        patch.type = "PatchFixture";
        patch.ops[0] = Op(PatchOpKind::Set, "extra.count", kSeven);
        const auto throughEmpty = ApplyPatch(empty, patch);
        ASSERT_FALSE(throughEmpty.has_value());
        EXPECT_EQ(throughEmpty.error().code, PatchErrorCode::NotFound);
        EXPECT_FALSE(empty.extra.has_value());
    }

    TEST(ReflectedPatchTest, ANotANumberArrives) {
        const PatchFixture from = MakeFilledPatchFixture();
        PatchFixture to = MakeFilledPatchFixture();
        to.ratio = std::numeric_limits<float>::quiet_NaN();
        to.precise = std::numeric_limits<double>::quiet_NaN();
        PatchFixture object = MakeFilledPatchFixture();

        const auto result = ApplyPatch(object, ThroughXml(Require(ReflectedDiff(from, to))));

        ASSERT_TRUE(result.has_value()) << Message(result).c_str();
        EXPECT_TRUE(std::isnan(object.ratio));
        EXPECT_TRUE(std::isnan(object.precise));
    }

}  // namespace BECore::Tests
