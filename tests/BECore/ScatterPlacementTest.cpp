#include <BECore/Scene/Spatial/ScatterPlacement.h>
#include <Common/Printers.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        constexpr Array<float, 1> kOneModel{1.0f};

        ScatterParams MakeArea() {
            ScatterParams params;
            params.weights = {kOneModel.data(), kOneModel.size()};
            params.area = {8.0f, 8.0f};
            params.spacing = 1.0f;
            params.seed = 7;
            params.groupSize = 4.0f;
            return params;
        }

        ScatterField Placed(const ScatterParams& params, const ScatterDensityMap* map = nullptr) {
            std::expected<ScatterField, String> field = PlaceScatter(params, map);
            EXPECT_TRUE(field) << (field ? "" : field.error().c_str());
            return field ? std::move(*field) : ScatterField{};
        }

        bool IsSame(const ScatterInstance& a, const ScatterInstance& b) {
            return a.position == b.position && a.sine == b.sine && a.cosine == b.cosine && a.scale == b.scale;
        }

        bool Holds(const ScatterField& field, const ScatterInstance& instance) {
            return std::any_of(field.instances.begin(), field.instances.end(), [&instance](const ScatterInstance& other) { return IsSame(instance, other); });
        }

        ScatterPlace PlaceAt(const Vec3& position, float turn = 0.0f, float scale = 1.0f, int32_t model = -1) {
            ScatterPlace place;
            place.position = position;
            place.turn = turn;
            place.scale = scale;
            place.model = model;
            return place;
        }

        /// A map of 2 x 2 texels with the red of each in row order
        ScatterDensityMap MakeMap(Vector<uint8_t>& rgba, const Array<uint8_t, 4>& reds) {
            rgba.assign(reds.size() * 4, 255);
            for (size_t i = 0; i < reds.size(); ++i) {
                rgba[i * 4] = reds[i];
            }
            return {{rgba.data(), rgba.size()}, 2, 2};
        }

    }  // namespace

    // The values were worked out apart from the engine: a change of them moves every field that was authored
    TEST(ScatterPlacementTest, ASeedPlacesTheSameInstancesToTheBitOnEveryPlatform) {
        ScatterParams params = MakeArea();
        params.area = {4.0f, 2.0f};
        params.spacing = 2.0f;
        params.minScale = 0.5f;
        params.maxScale = 2.0f;
        params.maxTurn = 90.0f;
        params.groupSize = 10.0f;

        const ScatterField field = Placed(params);

        ASSERT_EQ(field.instances.size(), 2u);
        ASSERT_EQ(field.groups.size(), 2u);
        EXPECT_EQ(field.instances[0].position, Vec3(-0x1.ef50fp+0f, 0.0f, 0x1.35f618p-2f));
        EXPECT_EQ(field.instances[0].sine, 0x1.058cbep-2f);
        EXPECT_EQ(field.instances[0].cosine, 0x1.ef046p-1f);
        EXPECT_EQ(field.instances[0].scale, 0x1.3045f4p-1f);
        EXPECT_EQ(field.groups[0].phase, 0x1.c23cep-4f);
        EXPECT_EQ(field.instances[1].position, Vec3(0x1.fed7b8p-1f, 0.0f, 0x1.30eb7p-2f));
        EXPECT_EQ(field.instances[1].sine, 0x1.9a6e48p-1f);
        EXPECT_EQ(field.instances[1].cosine, 0x1.3216d4p-1f);
        EXPECT_EQ(field.instances[1].scale, 0x1.76e57ap+0f);
        EXPECT_EQ(field.groups[1].phase, 0x1.ed6a5p-3f);
    }

    TEST(ScatterPlacementTest, EachInstanceHasAPhaseOfItsOwnThatAThinningMapLeavesAlone) {
        const ScatterField all = Placed(MakeArea());
        Vector<uint8_t> rgba;
        const ScatterDensityMap map = MakeMap(rgba, {255, 0, 255, 0});
        const ScatterField thinned = Placed(MakeArea(), &map);

        ASSERT_FALSE(thinned.instances.empty());
        for (const ScatterInstance& instance : thinned.instances) {
            const auto found = std::find_if(all.instances.begin(), all.instances.end(), [&instance](const ScatterInstance& other) { return IsSame(instance, other); });
            ASSERT_NE(found, all.instances.end());
            EXPECT_EQ(found->phase, instance.phase);
        }
        Vector<float> phases;
        for (const ScatterInstance& instance : all.instances) {
            EXPECT_GE(instance.phase, 0.0f);
            EXPECT_LT(instance.phase, 1.0f);
            phases.push_back(instance.phase);
        }
        std::sort(phases.begin(), phases.end());
        EXPECT_EQ(std::unique(phases.begin(), phases.end()), phases.end());
    }

    TEST(ScatterPlacementTest, AnotherSeedPlacesOtherInstances) {
        ScatterParams params = MakeArea();
        const ScatterField first = Placed(params);
        params.seed = 8;
        const ScatterField second = Placed(params);

        ASSERT_EQ(first.instances.size(), 64u);
        EXPECT_TRUE(std::none_of(second.instances.begin(), second.instances.end(), [&first](const ScatterInstance& instance) { return Holds(first, instance); }));
    }

    TEST(ScatterPlacementTest, TheDensityMapThinsByItsRedWithColumn0AtMinusXAndRow0AtMinusZ) {
        const ScatterParams params = MakeArea();
        const ScatterField all = Placed(params);
        Vector<uint8_t> rgba;
        // Only the texel of +X and -Z keeps
        const ScatterDensityMap map = MakeMap(rgba, {0, 255, 0, 0});

        const ScatterField thinned = Placed(params, &map);

        ASSERT_EQ(thinned.instances.size(), 16u);
        for (const ScatterInstance& instance : thinned.instances) {
            EXPECT_GE(instance.position.x, 0.0f);
            EXPECT_LE(instance.position.z, 0.0f);
            EXPECT_TRUE(Holds(all, instance)) << "a map moves nothing";
        }
    }

    TEST(ScatterPlacementTest, TheVariationStaysWithinItsLimitsOnTopOfAPlacesOwnValues) {
        const Vector<ScatterPlace> places(200, PlaceAt({1.0f, 2.0f, 3.0f}, 90.0f, 2.0f));
        ScatterParams params = MakeArea();
        params.places = {places.data(), places.size()};
        params.minScale = 0.5f;
        params.maxScale = 1.5f;
        params.maxTurn = 30.0f;

        const ScatterField field = Placed(params);

        ASSERT_EQ(field.instances.size(), places.size());
        float least = std::numeric_limits<float>::max();
        float most = 0.0f;
        for (const ScatterInstance& instance : field.instances) {
            EXPECT_EQ(instance.position, Vec3(1.0f, 2.0f, 3.0f));
            EXPECT_GE(instance.sine, std::sin(60.0f * 3.14159265f / 180.0f) - 1.0e-5f) << "60 to 120 degrees";
            least = std::min(least, instance.scale);
            most = std::max(most, instance.scale);
        }
        EXPECT_GE(least, 1.0f);
        EXPECT_LE(most, 3.0f);
        EXPECT_LT(least, 1.2f);
        EXPECT_GT(most, 2.8f);
    }

    TEST(ScatterPlacementTest, AnInstanceTurnsAboutYScalesAndMoves) {
        const Vector<ScatterPlace> places{PlaceAt({5.0f, 1.0f, 0.0f}, 450.0f, 2.0f)};
        ScatterParams params = MakeArea();
        params.places = {places.data(), places.size()};

        const Vec3 moved = Placed(params).instances.at(0).ToMatrix().TransformPoint({1.0f, 1.0f, 0.0f});

        // A quarter turn about +Y takes +X to -Z
        EXPECT_NEAR(moved.x, 5.0f, 1.0e-5f);
        EXPECT_NEAR(moved.y, 3.0f, 1.0e-5f);
        EXPECT_NEAR(moved.z, -2.0f, 1.0e-5f);
    }

    TEST(ScatterPlacementTest, EachGroupIsOneModelInOneCellAndTheyTileTheInstances) {
        constexpr Array<float, 3> kWeights{1.0f, 0.0f, 3.0f};
        ScatterParams params = MakeArea();
        params.weights = {kWeights.data(), kWeights.size()};
        params.area = {16.0f, 16.0f};

        const ScatterField field = Placed(params);

        uint32_t next = 0;
        Array<uint32_t, 3> ofModel{};
        for (const ScatterGroup& group : field.groups) {
            ASSERT_EQ(group.first, next);
            ASSERT_GT(group.count, 0u);
            next += group.count;
            ofModel.at(group.model) += group.count;
            EXPECT_GE(group.phase, 0.0f);
            EXPECT_LT(group.phase, 1.0f);
            const Vec3 head = field.instances[group.first].position;
            for (uint32_t i = group.first; i < group.first + group.count; ++i) {
                EXPECT_EQ(std::floor(field.instances[i].position.x / params.groupSize), std::floor(head.x / params.groupSize));
                EXPECT_EQ(std::floor(field.instances[i].position.z / params.groupSize), std::floor(head.z / params.groupSize));
            }
        }
        EXPECT_EQ(next, field.instances.size());
        EXPECT_EQ(field.instances.size(), 256u);
        EXPECT_EQ(ofModel[1], 0u) << "a weight of 0 is never chosen";
        EXPECT_GT(ofModel[2], ofModel[0] * 2);
        EXPECT_TRUE(std::is_sorted(field.groups.begin(), field.groups.end(), [](const ScatterGroup& a, const ScatterGroup& b) { return a.model < b.model; }));
    }

    TEST(ScatterPlacementTest, APlaceNamesItsModel) {
        constexpr Array<float, 2> kWeights{1.0f, 0.0f};
        const Vector<ScatterPlace> places{PlaceAt({}, 0.0f, 1.0f, 1), PlaceAt({})};
        ScatterParams params = MakeArea();
        params.weights = {kWeights.data(), kWeights.size()};
        params.places = {places.data(), places.size()};

        const ScatterField field = Placed(params);

        ASSERT_EQ(field.groups.size(), 2u);
        EXPECT_EQ(field.groups[0].model, 0u);
        EXPECT_EQ(field.groups[1].model, 1u);
    }

    TEST(ScatterPlacementTest, BadInputGivesNoInstancesAndAReason) {
        const auto reason = [](auto&& change) {
            ScatterParams params = MakeArea();
            change(params);
            const std::expected<ScatterField, String> field = PlaceScatter(params);
            EXPECT_FALSE(field);
            return field ? String{} : field.error();
        };
        const auto says = [](const String& text, StringView part) { return StringView{text}.find(part) != StringView::npos; };
        constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
        constexpr float kInf = std::numeric_limits<float>::infinity();
        static constexpr Array<float, 1> kNoWeight{0.0f};

        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.weights = {}; }), "no model"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.weights = {kNoWeight.data(), kNoWeight.size()}; }), "weight above 0"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.area.x = 0.0f; }), "area"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.area.y = kInf; }), "area"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.spacing = 0.0f; }), "spacing"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.spacing = kNan; }), "spacing"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.groupSize = -1.0f; }), "group size"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.maxTurn = kInf; }), "finite"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.spacing = 1.0e-30f; }), "more than"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.area = {1.0e38f, 1.0e38f}; }), "more than"));
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.groupSize = 1.0e-30f; }), "too far"));

        static const Vector<ScatterPlace> notANumber{PlaceAt({kNan, 0.0f, 0.0f})};
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.places = {notANumber.data(), notANumber.size()}; }), "finite"));
        static const Vector<ScatterPlace> noSuchModel{PlaceAt({}), PlaceAt({}, 0.0f, 1.0f, 1)};
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.places = {noSuchModel.data(), noSuchModel.size()}; }), "names model 1"));
        static const Vector<ScatterPlace> tooMany(kMaxScatterInstances + 1);
        EXPECT_TRUE(says(reason([](ScatterParams& p) { p.places = {tooMany.data(), tooMany.size()}; }), "more than"));
    }

}  // namespace BECore::Tests
