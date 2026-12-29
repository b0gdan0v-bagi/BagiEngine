#include <BECore/Reflection/TypedRef.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Components/SkeletonComponent.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/Spatial/AnimatorComponent.h>
#include <BECore/Scene/Spatial/DecalComponent.h>
#include <BECore/Scene/Spatial/EnvironmentComponent.h>
#include <BECore/Scene/Spatial/ModelScatterComponent.h>
#include <BECore/Scene/Spatial/PointLightComponent.h>
#include <BECore/Scene/Spatial/SpotLightComponent.h>
#include <BECore/Scene/Spatial/WindComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <Common/EngineEnvironment.h>
#include <Common/HostileFloats.h>
#include <Common/Printers.h>
#include <cmath>
#include <gtest/gtest.h>

namespace BECore::Tests {

    namespace {

        enum class Bound { FromZero, AboveZero };

        /// Writes one float field by its serialized name: a value that is not finite gets in through no reader and no `SetProperty`
        class FloatPoke final : public IPropertyVisitor {
        public:
            FloatPoke(StringView field, float value) : _field(field), _value(value) {}

            bool Visit(StringView name, float& value) override {
                if (name != _field) {
                    return false;
                }
                value = _value;
                _written = true;
                return true;
            }
            bool Visit(StringView, bool&) override {
                return false;
            }
            bool Visit(StringView, int8_t&) override {
                return false;
            }
            bool Visit(StringView, uint8_t&) override {
                return false;
            }
            bool Visit(StringView, int16_t&) override {
                return false;
            }
            bool Visit(StringView, uint16_t&) override {
                return false;
            }
            bool Visit(StringView, int32_t&) override {
                return false;
            }
            bool Visit(StringView, uint32_t&) override {
                return false;
            }
            bool Visit(StringView, int64_t&) override {
                return false;
            }
            bool Visit(StringView, uint64_t&) override {
                return false;
            }
            bool Visit(StringView, double&) override {
                return false;
            }
            bool Visit(StringView, PoolString&) override {
                return false;
            }
            bool Visit(StringView, String&) override {
                return false;
            }

            [[nodiscard]] bool Written() const {
                return _written;
            }

        private:
            StringView _field;
            float _value = 0.0f;
            bool _written = false;
        };

        size_t CountOf(const IComponent& component, StringView field) {
            const auto node = New<SceneNode>();
            ComponentProblems problems;
            component.ReportProblems(*node, problems);
            size_t count = 0;
            for (const ComponentProblem& problem : problems.GetAll()) {
                if (StringView(problem.field.data(), problem.field.size()) == field) {
                    ++count;
                }
            }
            return count;
        }

        /// @p write puts a number into the field of @p component that a problem calls @p field
        template <typename TWrite>
        void ExpectReportedOutside(const IComponent& component, StringView field, Bound bound, TWrite&& write) {
            for (const HostileNumber& number : HostileFloats()) {
                const float value = HostileFloat(number.value);
                const bool fits = std::isfinite(value) && (bound == Bound::AboveZero ? value > 0.0f : value >= 0.0f);
                write(value);
                EXPECT_EQ(CountOf(component, field), fits ? 0u : 1u) << field.data() << ": " << number.name;
            }
        }

        class ComponentNumberChecksTest : public ::testing::Test {
        protected:
            static void SetUpTestSuite() {
                EngineEnvironment::EnsureCoreServices();
            }
        };

    }  // namespace

    TEST_F(ComponentNumberChecksTest, TheRangeOfALampIsANumberAboveZero) {
        PointLightComponent point;
        ExpectReportedOutside(point, "range", Bound::AboveZero, [&](float value) { point._range = value; });
        SpotLightComponent spot;
        ExpectReportedOutside(spot, "range", Bound::AboveZero, [&](float value) { spot._range = value; });
    }

    TEST_F(ComponentNumberChecksTest, TheNumbersOfTheSkyAndOfTheWind) {
        EnvironmentComponent sky;
        ExpectReportedOutside(sky, "intensity", Bound::FromZero, [&](float value) { sky._intensity = value; });
        sky._intensity = 1.0f;
        ExpectReportedOutside(sky, "skyIntensity", Bound::FromZero, [&](float value) { sky._skyIntensity = value; });
        sky._skyIntensity = 1.0f;
        ExpectReportedOutside(sky, "fogDensity", Bound::FromZero, [&](float value) { sky._fogDensity = value; });

        WindComponent wind;
        ExpectReportedOutside(wind, "strength", Bound::FromZero, [&](float value) { wind._strength = value; });
        ExpectReportedOutside(wind, "gusts", Bound::FromZero, [&](float value) { wind._gusts = value; });
        ExpectReportedOutside(wind, "gustSize", Bound::AboveZero, [&](float value) { wind._gustSize = value; });
        ExpectReportedOutside(wind, "gustSpeed", Bound::FromZero, [&](float value) { wind._gustSpeed = value; });
        ExpectReportedOutside(wind, "swayFrequency", Bound::FromZero, [&](float value) { wind._swayFrequency = value; });
    }

    TEST_F(ComponentNumberChecksTest, TheTimesAndRatesOfAnAnimator) {
        AnimatorComponent animator;
        animator._events.emplace_back();
        animator._events[0].event = "step"_intern;
        ExpectReportedOutside(animator, "events", Bound::FromZero, [&](float value) { animator._events[0].time = value; });
        animator._events.clear();
        ExpectReportedOutside(animator, "speed", Bound::FromZero, [&](float value) { animator._speed = value; });
        animator._speed = 1.0f;
        ExpectReportedOutside(animator, "fade", Bound::FromZero, [&](float value) { animator._fade = value; });
        animator._fade = 0.0f;
        animator._layers.emplace_back();
        animator._layers[0].name = "upper"_intern;
        ExpectReportedOutside(animator, "layers", Bound::FromZero, [&](float value) { animator._layers[0].weight = value; });
        animator._layers[0].weight = 1.0f;
        ExpectReportedOutside(animator, "layers", Bound::FromZero, [&](float value) { animator._layers[0].speed = value; });
    }

    TEST_F(ComponentNumberChecksTest, TheRatesOfASkeleton) {
        SkeletonComponent skeleton;
        ExpectReportedOutside(skeleton, "speed", Bound::FromZero, [&](float value) { skeleton._speed = value; });
        skeleton._speed = 1.0f;
        ExpectReportedOutside(skeleton, "fade", Bound::FromZero, [&](float value) { skeleton._fade = value; });
        skeleton._fade = 0.0f;
        skeleton._layers.emplace_back();
        skeleton._layers[0].name = "upper"_intern;
        ExpectReportedOutside(skeleton, "layers", Bound::FromZero, [&](float value) { skeleton._layers[0].weight = value; });
        skeleton._layers[0].weight = 1.0f;
        ExpectReportedOutside(skeleton, "layers", Bound::FromZero, [&](float value) { skeleton._layers[0].speed = value; });
    }

    TEST_F(ComponentNumberChecksTest, EverySideOfADecalIsAboveZero) {
        DecalComponent decal;
        ExpectReportedOutside(decal, "size", Bound::AboveZero, [&](float value) { decal._size = {value, 1.0f, 1.0f}; });
        ExpectReportedOutside(decal, "size", Bound::AboveZero, [&](float value) { decal._size = {1.0f, value, 1.0f}; });
        ExpectReportedOutside(decal, "size", Bound::AboveZero, [&](float value) { decal._size = {1.0f, 1.0f, value}; });
    }

    TEST_F(ComponentNumberChecksTest, TheDrawDistanceOfAScatter) {
        ModelScatterComponent field;
        field._models.emplace_back();
        field._models[0].model = "tree.glb"_intern;
        ExpectReportedOutside(field, "drawDistance", Bound::FromZero, [&](float value) { field._drawDistance = value; });
    }

    TEST_F(ComponentNumberChecksTest, TheDistancesOfStreamedPieces) {
        WorldStreamingComponent world;
        for (const StringView field : {StringView("loadDistance"), StringView("unloadMargin"), StringView("pathAhead"), StringView("pathBehind"), StringView("budgetMB")}) {
            ExpectReportedOutside(world, field, Bound::FromZero, [&](float value) {
                FloatPoke poke(field, value);
                const TypedRef ref = TypedRef::Of(world);
                ref.type->acceptVisitor(ref.object, poke);
                ASSERT_TRUE(poke.Written());
            });
            FloatPoke reset(field, 1.0f);
            const TypedRef ref = TypedRef::Of(world);
            ref.type->acceptVisitor(ref.object, reset);
        }
        ExpectReportedOutside(world, "pieces", Bound::FromZero, [&](float value) {
            WorldPiece piece;
            piece.node = "block"_intern;
            piece.radius = value;
            world.SetPieces({&piece, 1});
        });
    }

}  // namespace BECore::Tests
