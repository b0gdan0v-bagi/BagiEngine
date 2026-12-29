#include <BECore/Particles/ParticleSimulation.h>
#include <Common/AllocCheck.h>
#include <Common/ParticleGeometry.h>
#include <Common/Printers.h>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>
#include <numbers>

namespace BECore::Tests {

    namespace {

        constexpr float kStep = 1.0f / 32.0f;  // a power of two: the sums of steps are exact
        constexpr float kTolerance = 1e-3f;
        constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;
        constexpr float kDegrees = 180.0f / std::numbers::pi_v<float>;
        constexpr int32_t kMany = 2000;
        const Vec3 kPlace{1.0f, 2.0f, 3.0f};

        /// Long-lived particles of one speed, born at the emitter and flying along its axis
        ParticleEffect MakeEffect() {
            ParticleEffect effect;
            effect.burstCount = kMany;
            effect.maxParticles = kMany;
            effect.lifetimeMin = 4.0f;
            effect.lifetimeMax = 4.0f;
            effect.speedMin = 2.0f;
            effect.speedMax = 2.0f;
            effect.spread = 0.0f;
            return effect;
        }

        /// Looping, with everything drawn at random, so only a rule of the simulation can make two runs agree
        ParticleEffect MakeRandomEffect() {
            ParticleEffect effect;
            effect.looping = true;
            effect.rate = 64.0f;
            effect.maxParticles = 256;
            effect.seed = 77;
            effect.lifetimeMin = 0.5f;
            effect.lifetimeMax = 1.5f;
            effect.speedMin = 0.2f;
            effect.speedMax = 0.8f;
            effect.spread = 90.0f;
            effect.gravityX = 0.25f;
            effect.gravityY = 0.5f;
            effect.gravityZ = -0.125f;
            effect.shape = ParticleShape::Circle;
            effect.shapeRadius = 0.5f;
            effect.sizeJitter = 0.5f;
            effect.rotationJitter = 45.0f;
            return effect;
        }

        /// Turned so that its +Y is the world's +X and its +X the world's -Y, with an uneven scale
        Mat4 TurnedEmitter() {
            return Mat4::Translation(kPlace) * Mat4::RotationZ(-kQuarterTurn) * Mat4::Scale({4.0f, 2.0f, 8.0f});
        }

        Vec3 VelocityOf(const Particle& particle) {
            return {particle.velocityX, particle.velocityY, particle.velocityZ};
        }

        Vec3 OriginOf(const Particle& particle) {
            return {particle.originX, particle.originY, particle.originZ};
        }

        void ExpectNear(const Vec3& actual, const Vec3& expected) {
            EXPECT_NEAR(actual.x, expected.x, kTolerance);
            EXPECT_NEAR(actual.y, expected.y, kTolerance);
            EXPECT_NEAR(actual.z, expected.z, kTolerance);
        }

        void ExpectBytesEqual(const Vector<Billboard>& expected, const Vector<Billboard>& actual) {
            ASSERT_EQ(expected.size(), actual.size());
            EXPECT_EQ(std::memcmp(expected.data(), actual.data(), expected.size() * sizeof(Billboard)), 0);
        }

        Vector<Billboard> Build(const ParticleSimulation& sim, const ParticleEffect& effect) {
            Vector<Billboard> billboards;
            BuildAllBillboards(sim, effect, Rect{}, Vec2{}, billboards);
            return billboards;
        }

    }  // namespace

    TEST(ParticleSimulation3DTest, TheConeIsAroundTheEmittersYAndFillsItsCapOfTheSphereEvenly) {
        for (const float spread : {0.0f, 90.0f, 360.0f}) {
            SCOPED_TRACE(spread);
            ParticleEffect effect = MakeEffect();
            effect.spread = spread;
            effect.direction = 135.0f;  // 2D alone
            ParticleSimulation sim;
            sim.Burst(effect, Mat4{}, kMany);
            ASSERT_EQ(sim.GetLiveCount(), static_cast<size_t>(kMany));

            const float edge = std::cos(spread * 0.5f / kDegrees);
            float lowest = 1.0f;
            float sumOfCos = 0.0f;
            Vec3 least{};
            Vec3 most{};
            for (const Particle& particle : sim.GetParticles()) {
                const Vec3 velocity = VelocityOf(particle);
                ASSERT_NEAR(velocity.Length(), 2.0f, kTolerance);
                const float cosTilt = velocity.y / velocity.Length();
                ASSERT_GE(cosTilt, edge - kTolerance);
                lowest = std::min(lowest, cosTilt);
                sumOfCos += cosTilt;
                least = {std::min(least.x, velocity.x), 0.0f, std::min(least.z, velocity.z)};
                most = {std::max(most.x, velocity.x), 0.0f, std::max(most.z, velocity.z)};
            }
            // Even over the area of the cap: the cosine of the tilt is uniform between the edge and the axis
            constexpr float kMeanTolerance = 0.03f;
            EXPECT_NEAR(sumOfCos / kMany, (1.0f + edge) * 0.5f, kMeanTolerance);
            EXPECT_NEAR(lowest, edge, kMeanTolerance);
            if (spread > 0.0f) {
                const float reach = 2.0f * (spread < 180.0f ? std::sin(spread * 0.5f / kDegrees) : 1.0f) * 0.9f;
                EXPECT_LT(least.x, -reach);
                EXPECT_GT(most.x, reach);
                EXPECT_LT(least.z, -reach);
                EXPECT_GT(most.z, reach);
            }
        }
    }

    TEST(ParticleSimulation3DTest, ATurnedEmitterAimsItsConeAndItsScaleSizesTheRectAlone) {
        ParticleEffect effect = MakeEffect();
        ParticleSimulation point;
        point.Burst(effect, TurnedEmitter(), 8);
        ASSERT_EQ(point.GetLiveCount(), 8u);
        for (const Particle& particle : point.GetParticles()) {
            ExpectNear(OriginOf(particle), kPlace);
            ExpectNear(VelocityOf(particle), {2.0f, 0.0f, 0.0f});  // the speed is not scaled
        }

        effect.shape = ParticleShape::Rect;
        ParticleSimulation rect;
        rect.Burst(effect, TurnedEmitter(), kMany);
        float farthestY = 0.0f;
        float farthestZ = 0.0f;
        for (const Particle& particle : rect.GetParticles()) {
            const Vec3 offset = OriginOf(particle) - kPlace;
            ASSERT_NEAR(offset.x, 0.0f, kTolerance);
            ASSERT_LE(std::abs(offset.y), 2.0f + kTolerance);
            ASSERT_LE(std::abs(offset.z), 4.0f + kTolerance);
            farthestY = std::max(farthestY, std::abs(offset.y));
            farthestZ = std::max(farthestZ, std::abs(offset.z));
        }
        EXPECT_GT(farthestY, 1.8f);
        EXPECT_GT(farthestZ, 3.6f);

        effect.shape = ParticleShape::Circle;
        effect.shapeRadius = 5.0f;
        ParticleSimulation disc;
        disc.Burst(effect, TurnedEmitter(), kMany);
        float farthest = 0.0f;
        for (const Particle& particle : disc.GetParticles()) {
            const Vec3 offset = OriginOf(particle) - kPlace;
            ASSERT_NEAR(offset.x, 0.0f, kTolerance) << "the disc is across the axis";
            ASSERT_LE(offset.Length(), 5.0f + kTolerance);
            farthest = std::max(farthest, offset.Length());
        }
        EXPECT_GT(farthest, 4.8f);
    }

    TEST(ParticleSimulation3DTest, GravityIsAVectorOfTheWorldWhateverTheEmittersTurn) {
        ParticleEffect effect = MakeEffect();
        effect.gravityX = 1.0f;
        effect.gravityY = -4.0f;
        effect.gravityZ = 3.0f;
        effect.burstCount = 1;
        ParticleSimulation sim;
        sim.Play();
        sim.Update(effect, TurnedEmitter(), 0.0f);
        sim.Update(effect, TurnedEmitter(), 2.0f);
        ASSERT_EQ(sim.GetLiveCount(), 1u);

        // origin + (2, 0, 0) * 2 + gravity * 2
        const Vec3 expected{7.0f, -6.0f, 9.0f};
        ExpectNear(sim.Position3DOf(sim.GetParticles()[0], effect), expected);
        const Vector<Billboard> billboards = Build(sim, effect);
        ASSERT_EQ(billboards.size(), 1u);
        ExpectNear(billboards[0].position, expected);

        effect.gravityZ = std::numeric_limits<float>::infinity();
        EXPECT_NEAR(sim.Position3DOf(sim.GetParticles()[0], effect).z, 3.0f, kTolerance);
    }

    TEST(ParticleSimulation3DTest, AFixedSeedGivesTheSamePlacesAndAnotherSeedOthers) {
        const auto run = [](uint32_t seed) {
            ParticleEffect effect = MakeRandomEffect();
            effect.seed = seed;
            ParticleSimulation sim;
            sim.Play();
            for (int i = 0; i < 64; ++i) {
                sim.Update(effect, TurnedEmitter(), kStep);
            }
            return Build(sim, effect);
        };

        const Vector<Billboard> first = run(5);
        ASSERT_GT(first.size(), 20u);
        ExpectBytesEqual(first, run(5));
        const Vector<Billboard> other = run(6);
        ASSERT_FALSE(other.empty());
        EXPECT_NE(first[0].position, other[0].position);
    }

    TEST(ParticleSimulation3DTest, TheNumberOfStepsDoesNotChangeThePicture) {
        const ParticleEffect effect = MakeRandomEffect();
        const auto run = [&effect](int steps) {
            ParticleSimulation sim;
            sim.Play();
            for (int i = 0; i < steps; ++i) {
                sim.Update(effect, TurnedEmitter(), 2.0f / static_cast<float>(steps));
            }
            return Build(sim, effect);
        };

        const Vector<Billboard> coarse = run(2);
        ASSERT_GT(coarse.size(), 20u);
        ExpectBytesEqual(coarse, run(16));
    }

    TEST(ParticleSimulation3DTest, AShiftMovesEveryLiveParticleAndLeavesItsFlightAsItWas) {
        const ParticleEffect effect = MakeRandomEffect();
        ParticleSimulation still;
        ParticleSimulation shifted;
        still.Play();
        shifted.Play();
        for (int i = 0; i < 20; ++i) {
            still.Update(effect, TurnedEmitter(), kStep);
            shifted.Update(effect, TurnedEmitter(), kStep);
        }
        const Vec3 offset{512.0f, 0.0f, -256.0f};
        shifted.Shift(offset);
        // Older ones die and new ones are born where the emitter is after the shift
        for (int i = 0; i < 20; ++i) {
            still.Update(effect, TurnedEmitter(), kStep);
            shifted.Update(effect, Mat4::Translation(-offset) * TurnedEmitter(), kStep);
        }

        ASSERT_EQ(shifted.GetLiveCount(), still.GetLiveCount());
        ASSERT_GT(still.GetLiveCount(), 0u);
        for (size_t i = 0; i < still.GetLiveCount(); ++i) {
            ExpectNear(shifted.Position3DOf(shifted.GetParticles()[i], effect), still.Position3DOf(still.GetParticles()[i], effect) - offset);
        }
    }

    TEST(ParticleSimulation3DTest, ABillboardCarriesTheCurvesTheTintAndTheFlipbookCell) {
        ParticleEffect effect = MakeEffect();
        effect.size = ParticleCurve(2.0f, 6.0f);
        effect.rotation = ParticleCurve(0.0f, 90.0f);
        effect.color.from = Color(200, 100, 50, 255);
        effect.color.to = Color(200, 100, 50, 55);
        effect.flipbook.columns = 2;
        effect.flipbook.rows = 2;
        ParticleSimulation sim;
        sim.Burst(effect, Mat4{}, 1, Color(255, 0, 255, 255));
        sim.Update(effect, Mat4{}, 2.0f);

        Vector<Billboard> billboards;
        ASSERT_EQ(BuildAllBillboards(sim, effect, Rect{16.0f, 32.0f, 32.0f, 32.0f}, Vec2{64.0f, 64.0f}, billboards), 1u);
        EXPECT_FLOAT_EQ(billboards[0].size.x, 4.0f);
        EXPECT_FLOAT_EQ(billboards[0].size.y, 4.0f);
        EXPECT_FLOAT_EQ(billboards[0].rotation, 45.0f);
        const Color color = billboards[0].color;
        EXPECT_EQ(color.r, 200);
        EXPECT_EQ(color.g, 0);
        EXPECT_EQ(color.b, 50);
        EXPECT_EQ(color.a, 155);
        // Half of the life is the third of four frames: the lower left cell of the source rect
        EXPECT_EQ(billboards[0].uvOffset, Vec2(0.25f, 0.75f));
        EXPECT_EQ(billboards[0].uvSize, Vec2(0.25f, 0.25f));
    }

    TEST(ParticleSimulation3DTest, ASplitIntoRangesGivesTheSameBytes) {
        const ParticleEffect effect = MakeRandomEffect();
        ParticleSimulation sim;
        sim.Play();
        for (int i = 0; i < 64; ++i) {
            sim.Update(effect, Mat4{}, kStep);
        }
        const Vector<Billboard> whole = Build(sim, effect);
        ASSERT_GT(whole.size(), 20u);

        Vector<Billboard> split;
        const ParticleSimulation::GeometryFrame frame = sim.PrepareBillboards(effect, Rect{}, Vec2{}, split);
        const size_t third = split.size() / 3;
        sim.BuildBillboardRange(frame, 2 * third, split.size(), split.data());
        sim.BuildBillboardRange(frame, 0, third, split.data());
        sim.BuildBillboardRange(frame, third, 2 * third, split.data());
        ExpectBytesEqual(whole, split);
    }

    TEST(ParticleSimulation3DTest, AZeroScaleAndANotFiniteMatrixStillGiveNumbers) {
        const ParticleEffect effect = MakeEffect();
        const float nan = std::numeric_limits<float>::quiet_NaN();
        for (const Mat4& emitter : {Mat4::Scale({0.0f, 0.0f, 0.0f}), Mat4::Scale({nan, nan, nan}) * Mat4::Translation({nan, nan, nan})}) {
            ParticleSimulation sim;
            sim.Burst(effect, emitter, 4);
            ASSERT_EQ(sim.GetLiveCount(), 4u);
            for (const Particle& particle : sim.GetParticles()) {
                ExpectNear(OriginOf(particle), {});
                ExpectNear(VelocityOf(particle), {0.0f, 2.0f, 0.0f});
            }
        }
    }

    TEST(ParticleSimulation3DTest, AReservedRunAllocatesNothing) {
        ParticleEffect effect = MakeRandomEffect();
        effect.rate = 400.0f;
        effect.lifetimeMin = 0.2f;
        effect.lifetimeMax = 0.4f;
        ParticleSimulation sim;
        sim.Reserve(effect.maxParticles);
        Vector<Billboard> billboards;
        billboards.reserve(static_cast<size_t>(effect.maxParticles));
        sim.Play();

        ExpectNoAllocations([&] {
            for (int i = 0; i < 64; ++i) {
                sim.Update(effect, TurnedEmitter(), kStep);
                sim.Burst(effect, TurnedEmitter(), 2);
                BuildAllBillboards(sim, effect, Rect{}, Vec2{}, billboards);
            }
        });
    }

}  // namespace BECore::Tests
