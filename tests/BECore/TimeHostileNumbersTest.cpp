// Every time, length, rate and count of a timeline, a tween, a clip and a particle effect takes each number of `HostileFloats()`: the run ends
// after a bounded number of visits and what reads back is finite.

#include <BECore/Animation/ClipTime.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipEventLog.h>
#include <BECore/ClipTestHelpers.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Math/Mat4.h>
#include <BECore/Particles/ParticleSimulation.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/HostileFloats.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>
#include <algorithm>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    using namespace ClipTest;

    namespace {

        /// What one call may call at most: the visits a timeline walks in full, with room for the callables of the last period
        constexpr size_t kCallBound = 2 * Timeline::kMaxStepVisits;
        constexpr float kFrame = 0.25f;
        constexpr float kLongStep = 1000.0f;

        struct Counted {
            size_t calls = 0;
            bool finite = true;

            auto Setter() {
                return [this](const float& value) {
                    ++calls;
                    finite = finite && std::isfinite(value);
                };
            }

            auto Callback() {
                return [this] { ++calls; };
            }

            /// The calls of one step, which starts the count over
            void ExpectBounded() {
                EXPECT_LE(calls, kCallBound);
                EXPECT_TRUE(finite);
                calls = 0;
            }
        };

        /// Where a number goes into a timeline
        struct TimelinePlace {
            const char* name;
            void (*add)(Timeline& timeline, float value, Counted& counted, bool looping);
            bool anchored = true;  ///< a clip of a plain length stands before the hostile part
        };

        TweenSettings Lasting(float duration, float delay = 0.0f) {
            return {.duration = duration, .delay = delay};
        }

        const TimelinePlace kTimelinePlaces[] = {
            {"tween duration", [](Timeline& t, float v, Counted& c, bool) { t.Append(0.0f, 1.0f, Lasting(v), c.Setter()); }},
            {"the only tween's duration", [](Timeline& t, float v, Counted& c, bool) { t.Append(0.0f, 1.0f, Lasting(v), c.Setter()).AppendCallback(c.Callback()); }, false},
            {"tween delay", [](Timeline& t, float v, Counted& c, bool) { t.Append(0.0f, 1.0f, Lasting(0.5f, v), c.Setter()); }},
            {"tween position", [](Timeline& t, float v, Counted& c, bool) { t.Insert(v, 0.0f, 1.0f, Lasting(0.5f), c.Setter()); }},
            {"callback position", [](Timeline& t, float v, Counted& c, bool) { t.InsertCallback(v, c.Callback()); }},
            {"delay between clips", [](Timeline& t, float v, Counted& c, bool) { t.AppendDelay(v).AppendCallback(c.Callback()); }},
            {"stretch position", [](Timeline& t, float v, Counted& c, bool) { t.InsertStretch(v, 0.5f, c.Setter(), c.Callback()); }},
            {"stretch length", [](Timeline& t, float v, Counted& c, bool) { t.InsertStretch(0.5f, v, c.Setter(), c.Callback()); }},
            {"sub-timeline clip duration",
             [](Timeline& t, float v, Counted& c, bool looping) {
                 Timeline sub;
                 sub.Append(0.0f, 1.0f, Lasting(v), c.Setter());
                 if (looping) {
                     sub.RepeatForever();
                 }
                 t.Append(std::move(sub));
             }},
            {"repeated sub-timeline in a repeat",
             [](Timeline& t, float v, Counted& c, bool) {
                 Timeline sub;
                 sub.Append(0.0f, 1.0f, Lasting(v), c.Setter()).Repeat(std::numeric_limits<int>::max());
                 t.Append(std::move(sub));
             }},
            {"sub-timeline position",
             [](Timeline& t, float v, Counted& c, bool) {
                 Timeline sub;
                 sub.AppendCallback(c.Callback()).Append(0.0f, 1.0f, Lasting(0.5f), c.Setter());
                 t.Insert(v, std::move(sub));
             }},
        };

        enum class Looping : uint8_t { Once, Forever, ForeverYoyo, Count };

        Timeline MakeTimeline(const TimelinePlace& place, float value, Looping looping, Counted& counted) {
            Timeline timeline;
            if (place.anchored) {
                timeline.Append(0.0f, 1.0f, Lasting(0.5f), counted.Setter());
            }
            place.add(timeline, value, counted, looping != Looping::Once);
            if (looping != Looping::Once) {
                timeline.RepeatForever().Yoyo(looping == Looping::ForeverYoyo);
            }
            return timeline;
        }

        void ExpectFiniteTimes(const Timeline& timeline) {
            EXPECT_TRUE(std::isfinite(timeline.GetTime())) << timeline.GetTime();
            // An endless timeline with a length has the one infinite duration the contract names
            if (timeline.IsEndless()) {
                EXPECT_FALSE(std::isnan(timeline.GetDuration()));
            } else {
                EXPECT_TRUE(std::isfinite(timeline.GetDuration())) << timeline.GetDuration();
            }
        }

        /// @p value as the place of a clip and as every argument of the walk
        void RunTimeline(const TimelinePlace& place, float value, Looping looping) {
            Counted counted;
            Timeline timeline = MakeTimeline(place, value, looping, counted);
            ExpectFiniteTimes(timeline);
            for (const float dt : {kFrame, value, kLongStep, value, std::numeric_limits<float>::max(), std::numeric_limits<float>::max()}) {
                SCOPED_TRACE(dt);
                timeline.Advance(dt);
                counted.ExpectBounded();
                ExpectFiniteTimes(timeline);
            }
            for (const float time : {value, kLongStep, value}) {
                SCOPED_TRACE(time);
                timeline.Seek(time);
                counted.ExpectBounded();
                ExpectFiniteTimes(timeline);
            }
            timeline.Reset();
            for (const float time : {value, value, kLongStep, std::numeric_limits<float>::max()}) {
                SCOPED_TRACE(time);
                timeline.Evaluate(time);
                counted.ExpectBounded();
                ExpectFiniteTimes(timeline);
            }
        }

        /// Where a number goes into a manager: the handle of what it started, fed with the same number afterwards
        struct TweenPlace {
            const char* name;
            IntrusivePtr<TweenHandle> (*start)(TweenManager& manager, float value, Counted& counted);
        };

        Timeline HalfSecond(Counted& counted, bool looping) {
            Timeline timeline;
            timeline.Append(0.0f, 1.0f, Lasting(0.5f), counted.Setter());
            if (looping) {
                timeline.RepeatForever();
            }
            return timeline;
        }

        const TweenPlace kTweenPlaces[] = {
            {"start duration", [](TweenManager& m, float v, Counted& c) { return m.Start<float>(0.0f, 1.0f, Lasting(v), c.Setter()); }},
            {"start delay", [](TweenManager& m, float v, Counted& c) { return m.Start<float>(0.0f, 1.0f, Lasting(0.5f, v), c.Setter()); }},
            {"delay seconds", [](TweenManager& m, float v, Counted& c) { return m.Delay(v, c.Callback()); }},
            {"loop duration", [](TweenManager& m, float v, Counted& c) { return m.Loop<float>(0.0f, 1.0f, Lasting(v), c.Setter()); }},
            {"loop delay", [](TweenManager& m, float v, Counted& c) { return m.Loop<float>(0.0f, 1.0f, Lasting(0.5f, v), c.Setter()); }},
            {"play delay", [](TweenManager& m, float v, Counted& c) { return m.Play(HalfSecond(c, false), v); }},
            {"endless play delay", [](TweenManager& m, float v, Counted& c) { return m.Play(HalfSecond(c, true), v); }},
            {"play clip duration",
             [](TweenManager& m, float v, Counted& c) {
                 Timeline timeline;
                 timeline.Append(0.0f, 1.0f, Lasting(v), c.Setter());
                 return m.Play(std::move(timeline));
             }},
            {"endless play clip duration",
             [](TweenManager& m, float v, Counted& c) {
                 Timeline timeline;
                 timeline.Append(0.0f, 1.0f, Lasting(v), c.Setter()).RepeatForever();
                 return m.Play(std::move(timeline));
             }},
        };

        void ExpectFiniteHandle(const TweenHandle& handle) {
            EXPECT_TRUE(std::isfinite(handle.GetTime())) << handle.GetTime();
            EXPECT_TRUE(handle.GetProgress() >= 0.0f && handle.GetProgress() <= 1.0f) << handle.GetProgress();
        }

        void RunTween(const TweenPlace& place, float value) {
            Counted counted;
            TweenManager manager;
            const IntrusivePtr<TweenHandle> handle = place.start(manager, value, counted);
            const auto step = [&](float dt) {
                SCOPED_TRACE(dt);
                manager.Advance(dt);
                counted.ExpectBounded();
                ExpectFiniteHandle(*handle);
            };
            step(kFrame);
            step(value);
            step(kLongStep);
            step(std::numeric_limits<float>::max());
            step(std::numeric_limits<float>::max());
            handle->SetSpeed(value);
            step(kFrame);
            step(value);
            step(std::numeric_limits<float>::max());
            handle->Seek(value);
            counted.ExpectBounded();
            ExpectFiniteHandle(*handle);
            step(kFrame);
            handle->Cancel();
            ExpectFiniteHandle(*handle);
        }

        /// Where a number of a clip goes; the clip is played by the component afterwards
        struct ClipPlace {
            const char* name;
            void (*write)(AnimationClip& clip, float value);
        };

        ClipTrack SpeedRamp(float firstTime, float lastTime) {
            return FloatTrack("component/ClipProbe/speed", {Key(firstTime, 0.0f), Key(lastTime, 8.0f)});
        }

        const ClipPlace kClipPlaces[] = {
            {"last key time", [](AnimationClip& clip, float v) { clip.tracks = {SpeedRamp(0.0f, v)}; }},
            {"first key time", [](AnimationClip& clip, float v) { clip.tracks = {SpeedRamp(v, 1.0f)}; }},
            {"both key times", [](AnimationClip& clip, float v) { clip.tracks = {SpeedRamp(v, v)}; }},
            {"event time",
             [](AnimationClip& clip, float v) {
                 clip.tracks = {SpeedRamp(0.0f, 1.0f)};
                 clip.events = {EventKey("tick", v)};
             }},
            {"the only event's time", [](AnimationClip& clip, float v) { clip.events = {EventKey("tick", v)}; }},
            {"particle start",
             [](AnimationClip& clip, float v) {
                 clip.tracks = {SpeedRamp(0.0f, 1.0f)};
                 clip.subTracks = {ParticleSubTrack("", v, 0.5f)};
             }},
            {"particle length",
             [](AnimationClip& clip, float v) {
                 clip.tracks = {SpeedRamp(0.0f, 1.0f)};
                 clip.subTracks = {ParticleSubTrack("", 0.25f, v)};
             }},
        };

        /// An `int32_t` of an effect from a hostile number: saturated, NaN is 0
        int32_t HostileInt(float value) {
            if (std::isnan(value)) {
                return 0;
            }
            return static_cast<int32_t>(std::clamp(static_cast<double>(value), static_cast<double>(std::numeric_limits<int32_t>::min()), static_cast<double>(std::numeric_limits<int32_t>::max())));
        }

        struct EffectField {
            const char* name;
            void (*write)(ParticleEffect& effect, float value);
        };

        const EffectField kEffectFields[] = {
            {"rate", [](ParticleEffect& e, float v) { e.rate = v; }},
            {"burstCount", [](ParticleEffect& e, float v) { e.burstCount = HostileInt(v); }},
            {"maxParticles", [](ParticleEffect& e, float v) { e.maxParticles = HostileInt(v); }},
            {"lifetimeMin", [](ParticleEffect& e, float v) { e.lifetimeMin = v; }},
            {"lifetimeMax", [](ParticleEffect& e, float v) { e.lifetimeMax = v; }},
            {"both lifetimes", [](ParticleEffect& e, float v) { e.lifetimeMin = e.lifetimeMax = v; }},
            {"shapeRadius", [](ParticleEffect& e, float v) { e.shape = ParticleShape::Circle, e.shapeRadius = v; }},
            {"speedMin", [](ParticleEffect& e, float v) { e.speedMin = v; }},
            {"speedMax", [](ParticleEffect& e, float v) { e.speedMax = v; }},
            {"direction", [](ParticleEffect& e, float v) { e.direction = v; }},
            {"spread", [](ParticleEffect& e, float v) { e.spread = v; }},
            {"gravityX", [](ParticleEffect& e, float v) { e.gravityX = v; }},
            {"gravityY", [](ParticleEffect& e, float v) { e.gravityY = v; }},
            {"gravityZ", [](ParticleEffect& e, float v) { e.gravityZ = v; }},
            {"size.from", [](ParticleEffect& e, float v) { e.size.from = v; }},
            {"size.to", [](ParticleEffect& e, float v) { e.size.to = v; }},
            {"sizeJitter", [](ParticleEffect& e, float v) { e.sizeJitter = v; }},
            {"rotation.from", [](ParticleEffect& e, float v) { e.rotation.from = v; }},
            {"rotation.to", [](ParticleEffect& e, float v) { e.rotation.to = v; }},
            {"rotationJitter", [](ParticleEffect& e, float v) { e.rotationJitter = v; }},
            {"flipbook.columns", [](ParticleEffect& e, float v) { e.flipbook.columns = HostileInt(v); }},
            {"flipbook.rows", [](ParticleEffect& e, float v) { e.flipbook.rows = HostileInt(v); }},
            {"flipbook.frames", [](ParticleEffect& e, float v) { e.flipbook.columns = e.flipbook.rows = 4, e.flipbook.frames = HostileInt(v); }},
            {"flipbook.fps", [](ParticleEffect& e, float v) { e.flipbook.columns = 4, e.flipbook.mode = ParticleFlipbookMode::Loop, e.flipbook.fps = v; }},
        };

        bool IsFinite(const Particle& particle) {
            const float values[] = {particle.originX,   particle.originY,  particle.originZ,   particle.velocityX,      particle.velocityY,
                                    particle.velocityZ, particle.lifetime, particle.sizeScale, particle.rotationOffset, static_cast<float>(particle.spawnTime)};
            return std::all_of(std::begin(values), std::end(values), [](float value) { return std::isfinite(value); });
        }

        void ExpectFiniteSimulation(const ParticleSimulation& simulation, const ParticleEffect& effect, Vector<GeometryVertex>& vertices, Vector<int>& indices, Vector<Billboard>& billboards) {
            const ParticleEffect clean = effect.Sanitized();
            EXPECT_TRUE(std::isfinite(simulation.GetTime()));
            ASSERT_LE(simulation.GetLiveCount(), static_cast<size_t>(ParticleLimits::kMaxParticles));
            simulation.BuildGeometry(effect, {}, {64.0f, 64.0f}, vertices, indices);
            simulation.BuildBillboards(effect, {}, {64.0f, 64.0f}, billboards);
            bool finite = true;
            for (const Particle& particle : simulation.GetParticles()) {
                const Vec2 position = simulation.PositionOf(particle, clean);
                const Vec3 position3D = simulation.Position3DOf(particle, clean);
                finite =
                    finite && IsFinite(particle) && std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position3D.x) && std::isfinite(position3D.y) && std::isfinite(position3D.z);
            }
            for (const GeometryVertex& vertex : vertices) {
                finite = finite && std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.u) && std::isfinite(vertex.v);
            }
            for (const Billboard& billboard : billboards) {
                finite = finite && std::isfinite(billboard.size.x) && std::isfinite(billboard.rotation) && std::isfinite(billboard.uvOffset.x) && std::isfinite(billboard.uvSize.x);
            }
            EXPECT_TRUE(finite);
        }

        void RunParticles(const EffectField& field, float value, bool looping, bool spatial) {
            ParticleEffect effect;
            effect.looping = looping;
            field.write(effect, value);
            ParticleSimulation simulation;
            Vector<GeometryVertex> vertices;
            Vector<int> indices;
            Vector<Billboard> billboards;
            simulation.Play();
            for (const float dt : {kFrame, value, kFrame, value, kLongStep, kFrame}) {
                SCOPED_TRACE(dt);
                if (spatial) {
                    simulation.Update(effect, Mat4::Identity(), dt);
                    simulation.Burst(effect, Mat4::Identity(), HostileInt(value));
                } else {
                    simulation.Update(effect, Rect{0.0f, 0.0f, value, value}, dt);
                    simulation.Burst(effect, Vec2{value, value}, HostileInt(value));
                }
                ExpectFiniteSimulation(simulation, effect, vertices, indices, billboards);
            }
        }

    }  // namespace

    TEST(TimeHostileNumbersTest, TheTimeOfAnEndlessRunStopsAtTheLargestFloat) {
        constexpr float kMax = std::numeric_limits<float>::max();
        Timeline timeline;
        timeline.AppendDelay(kMax).RepeatForever();
        timeline.Advance(kMax);
        timeline.Advance(kMax);
        EXPECT_EQ(timeline.GetTime(), kMax);
    }

    TEST(TimeHostileNumbersTest, ATimelineTakesEveryNumberAsATimeAndAsALength) {
        for (const HostileNumber& number : HostileFloats()) {
            for (const TimelinePlace& place : kTimelinePlaces) {
                for (auto looping = Looping::Once; looping != Looping::Count; looping = static_cast<Looping>(static_cast<uint8_t>(looping) + 1)) {
                    SCOPED_TRACE(::testing::Message() << place.name << " = " << number.name << ", looping " << static_cast<int>(looping));
                    RunTimeline(place, HostileFloat(number.value), looping);
                }
            }
        }
    }

    TEST(TimeHostileNumbersTest, ATweenTakesEveryNumberAsADurationADelayAStepASpeedAndASeek) {
        for (const HostileNumber& number : HostileFloats()) {
            for (const TweenPlace& place : kTweenPlaces) {
                SCOPED_TRACE(::testing::Message() << place.name << " = " << number.name);
                RunTween(place, HostileFloat(number.value));
            }
        }
    }

    TEST(TimeHostileNumbersTest, TheClipTimeOfEveryNumberIsInsideTheClip) {
        for (const HostileNumber& time : HostileFloats()) {
            for (const HostileNumber& duration : HostileFloats()) {
                for (const bool loop : {false, true}) {
                    SCOPED_TRACE(::testing::Message() << "time " << time.name << ", duration " << duration.name << ", loop " << loop);
                    const float length = HostileFloat(duration.value);
                    // A time of a player is a float
                    const double at = HostileFloat(time.value);
                    const float result = LoopedClipTime(at, length, loop);
                    // A time that is not finite has no place in a clip: the callers check it first
                    if (std::isfinite(at)) {
                        EXPECT_TRUE(std::isfinite(result)) << result;
                        EXPECT_TRUE(result >= 0.0f && result <= (length > 0.0f ? length : 0.0f)) << result;
                    }
                    EXPECT_TRUE(std::isfinite(PositiveOrZero(length)));
                }
            }
        }
    }

    TEST(TimeHostileNumbersTest, AParticleEffectTakesEveryNumberAsATimeALengthARateAndACount) {
        for (const HostileNumber& number : HostileFloats()) {
            for (const EffectField& field : kEffectFields) {
                for (const bool looping : {false, true}) {
                    for (const bool spatial : {false, true}) {
                        SCOPED_TRACE(::testing::Message() << field.name << " = " << number.name << ", looping " << looping << ", 3D " << spatial);
                        RunParticles(field, HostileFloat(number.value), looping, spatial);
                    }
                }
            }
        }
    }

    class TimeHostileNumbersSceneTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="Main"><nodes><node name="A"><components>)"
                                              R"(<component type="ClipProbe"/><component type="ParticleEmitterComponent"/>)"
                                              R"(<component type="AnimationPlayerComponent" playOnStart="false"/>)"
                                              R"(</components></node></nodes></scene></scenes></SceneManager>)"));
            _manager = LoadTestScenes(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            const auto& nodes = Require(_manager->GetSceneByName("Main"_intern)).GetRootNode().GetChildren();
            _node = Require(nodes.empty() ? nullptr : &nodes.front());
        }

        void TearDown() override {
            _node.Reset();
            EngineEnvironment::UseSceneManager({});
            _manager.Reset();
            CoreManager::GetTweens().Clear();
        }

        AnimationPlayerComponent& Player() {
            return Require(_node->GetComponent<AnimationPlayerComponent>());
        }

        float ProbeSpeed() {
            return Require(_node->GetComponent<ClipProbe>())._speed;
        }

        void SetClip(const AnimationClip& clip) {
            Player().Stop();
            Player()._clip = clip;
            Player().OnPropertyWritten("clip");
        }

        /// One frame of the tweens: what the clip sends is bounded and what it wrote and answers is finite
        void Step(float dt, EventLog& log) {
            SCOPED_TRACE(dt);
            log.heard.clear();
            CoreManager::GetTweens().Advance(dt);
            EXPECT_LE(log.heard.size(), kCallBound);
            ExpectFinitePlayer();
        }

        void ExpectFinitePlayer() {
            EXPECT_TRUE(std::isfinite(Player().GetTime())) << Player().GetTime();
            EXPECT_TRUE(std::isfinite(ProbeSpeed())) << ProbeSpeed();
            EXPECT_TRUE(std::isfinite(Player()._speed)) << Player()._speed;
            const float weight = Player().GetLayerWeight(PoolString());
            EXPECT_TRUE(weight >= 0.0f && weight <= 1.0f) << weight;
        }

        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneNode> _node;
    };

    TEST_F(TimeHostileNumbersSceneTest, AClipTakesEveryNumberAsAKeyTimeAnEventTimeAndAStretch) {
        EventLog log;
        size_t played = 0;
        for (const HostileNumber& number : HostileFloats()) {
            for (const ClipPlace& place : kClipPlaces) {
                for (const bool loop : {false, true}) {
                    SCOPED_TRACE(::testing::Message() << place.name << " = " << number.name << ", loop " << loop);
                    const float value = HostileFloat(number.value);
                    AnimationClip clip;
                    clip.loop = loop;
                    place.write(clip, value);
                    SetClip(clip);
                    if (!Player().Play()) {
                        continue;
                    }
                    ++played;
                    for (const float dt : {kFrame, value, kLongStep, value, std::numeric_limits<float>::max(), kFrame}) {
                        Step(dt, log);
                    }
                }
            }
        }
        // A clip that sanitizing empties is refused; most keep a track or an event
        EXPECT_GT(played, std::size(HostileFloats()) * std::size(kClipPlaces));
    }

    TEST_F(TimeHostileNumbersSceneTest, TheCallsOfThePlayerThatTakeSecondsTakeEveryNumber) {
        AnimationClip clip = ClipOf({SpeedRamp(0.0f, 1.0f)});
        clip.events = {EventKey("tick", 0.5f)};
        EventLog log;
        for (const HostileNumber& number : HostileFloats()) {
            for (const bool loop : {false, true}) {
                SCOPED_TRACE(::testing::Message() << number.name << ", loop " << loop);
                const float value = HostileFloat(number.value);
                clip.loop = loop;
                SetClip(clip);
                ASSERT_TRUE(Player().Play());
                Player().Seek(value);
                ExpectFinitePlayer();
                Step(kFrame, log);
                Player().SetSpeed(value);
                Step(kFrame, log);
                Step(value, log);
                ASSERT_TRUE(Player().SetSpeed(1.0f));
                Player().FadeLayer(PoolString(), 0.5f, value);
                Step(kFrame, log);
                Step(value, log);
                Player().CrossFade(PoolString(), value);
                Step(kFrame, log);
                Step(kLongStep, log);
                Player().Seek(value);
                ExpectFinitePlayer();
                Step(kFrame, log);
            }
        }
    }

}  // namespace BECore::Tests
