// An AnimationClip played on a node tree (BECore/Clips/ClipPlayer): what each kind of track writes and when, the paths, every reason a track is skipped, and what the handle can do.

#include <BECore/Animation/Easing.h>
#include <BECore/Animation/ScopedTween.h>
#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipTestTypes.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/AllocCheck.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <Generated/ClipTestTypes.gen.hpp>
#include <TaskSystem/Task.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ClipTest;

    namespace {

        // Frame times and times of keys are powers of two, so the sums and the interpolated numbers are exact
        constexpr float kFrame = 0.25f;
        constexpr StringView kClipName = "PlayTestClip";

        constexpr const char* kScenesXml = R"(<SceneManager><scenes><scene type="Scene" name="Main"/></scenes></SceneManager>)";

        ClipKey Key(float time, float value, EaseType ease = EaseType::Linear) {
            ClipKey key;
            key.time = time;
            key.value = value;
            key.ease = ease;
            return key;
        }

        ClipKey FlagKey(float time, bool on) {
            ClipKey key;
            key.time = time;
            key.on = on;
            return key;
        }

        ClipKey TintKey(float time, Color color) {
            ClipKey key;
            key.time = time;
            key.color = color;
            return key;
        }

        ClipKey OffsetKey(float time, float x, float y) {
            ClipKey key;
            key.time = time;
            key.value = x;
            key.valueY = y;
            return key;
        }

        ClipTrack Track(StringView path, ClipTrackKind kind, std::initializer_list<ClipKey> keys) {
            ClipTrack track;
            track.path = String(path);
            track.kind = kind;
            track.keys = Vector<ClipKey>(keys);
            return track;
        }

        ClipTrack FloatTrack(StringView path, std::initializer_list<ClipKey> keys) {
            return Track(path, ClipTrackKind::Float, keys);
        }

        AnimationClip ClipOf(std::initializer_list<ClipTrack> tracks) {
            AnimationClip clip;
            clip.tracks = Vector<ClipTrack>(tracks);
            return clip;
        }

        /// A clip with a track of every kind over `ClipProbe`, one second long
        AnimationClip EveryKind() {
            return ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}),
                           Track("component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.0f, false), FlagKey(0.5f, true)}),
                           Track("component/ClipProbe/tint", ClipTrackKind::Color, {TintKey(0.0f, Color{0, 0, 0, 255}), TintKey(1.0f, Color{200, 100, 40, 255})}),
                           Track("component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, 0.0f, 0.0f), OffsetKey(1.0f, 4.0f, 8.0f)})});
        }

        /// What a `ClipProbe` holds of the fields `EveryKind` writes
        struct Snapshot {
            float speed = 0.0f;
            bool visible = false;
            Color tint{};
            Vec2 offset{};

            bool operator==(const Snapshot& other) const {
                return speed == other.speed && visible == other.visible && tint.r == other.tint.r && tint.g == other.tint.g && tint.b == other.tint.b && tint.a == other.tint.a &&
                       offset.x == other.offset.x && offset.y == other.offset.y;
            }
        };

        Snapshot SnapshotOf(const ClipProbe& probe) {
            return {probe._speed, probe._visible, probe._tint, probe._offset};
        }

        /// A component that no registry holds: it answers `GetTypeMeta()` as a type of the engine does, and the generator never saw it
        class ClipUnlisted : public IComponent {
        public:
            static const ClassMeta& Meta() {
                static constexpr ClassMeta kMeta{StringUtils::GetHash("ClipUnlisted"), "ClipUnlisted"};
                return kMeta;
            }

            const ClassMeta& GetTypeMeta() const override {
                return Meta();
            }

            bool HasOnDraw() const override {
                return false;
            }
        };

        Task<void> AwaitHandle(IntrusivePtr<TweenHandle> handle, Vector<TweenResult>& results) {
            results.push_back(co_await AwaitTween(std::move(handle)));
        }

    }  // namespace

    class ClipPlayTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(kScenesXml));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            _root = Require(_manager->GetSceneByName("Main"_intern)).CreateNode("Root"_intern);
        }

        void TearDown() override {
            _root.Reset();
            _manager.Reset();
        }

        Scene& MainScene() {
            return Require(_manager->GetSceneByName("Main"_intern));
        }

        /// A node of @p name under @p parent with a probe on it
        IntrusivePtr<SceneNode> ProbeNode(StringView name, SceneNode* parent = nullptr) {
            IntrusivePtr<SceneNode> node = MainScene().CreateNode(PoolString::Intern(name), parent != nullptr ? parent : _root.Get());
            node->AddComponent(New<ClipProbe>());
            return node;
        }

        static ClipProbe& Probe(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<ClipProbe>());
        }

        /// What @p clip leaves on a fresh probe after a play of @p seconds, in frames of `kFrame`
        Snapshot AfterAPlay(const AnimationClip& clip, float seconds) {
            TweenManager tweens;
            const IntrusivePtr<SceneNode> node = ProbeNode("Reference");
            const auto handle = PlayClip(tweens, *node, clip);
            for (float elapsed = 0.0f; elapsed < seconds; elapsed += kFrame) {
                tweens.Advance(std::min(kFrame, seconds - elapsed));
            }
            const Snapshot snapshot = SnapshotOf(Probe(node));
            _root->RemoveChild(node.Get());
            return snapshot;
        }

        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneNode> _root;
    };

    TEST(ClipPathTest, ThePathIsChildrenThenAComponentThenTheProperty) {
        const auto plain = ParseClipPath("component/TransformComponent/x");
        ASSERT_TRUE(plain.has_value()) << plain.error().c_str();
        EXPECT_TRUE(plain->children.empty());
        EXPECT_EQ(plain->component, "TransformComponent");
        EXPECT_EQ(plain->property, "x");

        const auto nested = ParseClipPath("child/a/child/b c/component/ClipProbe/offset.y");
        ASSERT_TRUE(nested.has_value()) << nested.error().c_str();
        ASSERT_EQ(nested->children.size(), 2U);
        EXPECT_EQ(nested->children[0], "a");
        EXPECT_EQ(nested->children[1], "b c");
        EXPECT_EQ(nested->component, "ClipProbe");
        EXPECT_EQ(nested->property, "offset.y");

        const auto quoted = ParseClipPath(R"(component/ClipProbe/map["a/b"])");
        ASSERT_TRUE(quoted.has_value());
        EXPECT_EQ(quoted->property, R"(map["a/b"])");
    }

    TEST(ClipPathTest, AnythingElseIsRefusedWithAReason) {
        for (const StringView bad :
             {"", "x", "component", "component/", "component/T", "component/T/", "component//x", "child/", "child//component/T/x", "child/a", "child/a/x", "node/a/component/T/x"}) {
            const auto parts = ParseClipPath(bad);
            EXPECT_FALSE(parts.has_value()) << String(bad).c_str();
            if (!parts.has_value()) {
                EXPECT_FALSE(parts.error().empty()) << String(bad).c_str();
            }
        }
    }

    TEST_F(ClipPlayTest, EveryKindWritesItsKeysAndEasesBetweenThem) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        ClipBindReport report;
        const auto handle = PlayClip(tweens, *node, EveryKind(), {}, &report);
        EXPECT_EQ(report.resolved, 4U);
        EXPECT_EQ(report.skipped, 0U);
        const ClipProbe& probe = Probe(node);

        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 2.0f);
        EXPECT_FALSE(probe._visible);
        EXPECT_EQ(probe._tint.r, 50);
        EXPECT_EQ(probe._tint.g, 25);
        EXPECT_EQ(probe._offset.x, 1.0f);
        EXPECT_EQ(probe._offset.y, 2.0f);

        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 4.0f);
        EXPECT_TRUE(probe._visible) << "a step writes the next key exactly at its time";
        EXPECT_EQ(probe._tint.b, 20);

        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 6.0f);
        EXPECT_TRUE(probe._visible) << "the last key is held";

        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 8.0f);
        EXPECT_EQ(probe._tint.r, 200);
        EXPECT_EQ(probe._offset.y, 8.0f);
        EXPECT_TRUE(handle->IsFinished());

        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 8.0f) << "nothing writes after the end";
    }

    TEST_F(ClipPlayTest, TheEaseOfAKeyShapesTheStretchThatStartsAtIt) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        const auto handle = PlayClip(tweens, *node, ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f, EaseType::QuadOut), Key(1.0f, 8.0f, EaseType::CubicIn)})}));
        tweens.Advance(0.5f);
        EXPECT_FLOAT_EQ(Probe(node)._speed, 8.0f * Ease(EaseType::QuadOut, 0.5f));
    }

    TEST_F(ClipPlayTest, ATrackHoldsItsFirstKeyBeforeItAndItsLastAfterItAndTwoKeysAtOneTimeAreAStep) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        const auto handle = PlayClip(tweens, *node,
                                     ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.5f, 3.0f), Key(0.5f, 7.0f), Key(1.0f, 7.0f)}),
                                             Track("component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.25f, true), FlagKey(1.0f, false)})}));
        const ClipProbe& probe = Probe(node);
        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 3.0f) << "before the first key the first key is written";
        EXPECT_TRUE(probe._visible);

        tweens.Advance(kFrame);
        EXPECT_EQ(probe._speed, 7.0f) << "the later of two keys at one time wins from that time on";
        EXPECT_TRUE(probe._visible) << "a bool holds its key until the next one's time";

        tweens.Advance(kFrame * 2.0f);
        EXPECT_FALSE(probe._visible);
    }

    TEST_F(ClipPlayTest, ATransformComponentMovedByXShowsInItsWorldPositionAndMovesItsChildren) {
        TweenManager tweens;
        IntrusivePtr<SceneNode> parent = MainScene().CreateNode("Parent"_intern, _root.Get());
        parent->AddComponent(New<TransformComponent>());
        IntrusivePtr<SceneNode> child = MainScene().CreateNode("Child"_intern, parent.Get());
        child->AddComponent(New<TransformComponent>());
        Require(child->GetComponent<TransformComponent>()).SetPosition2D({5.0f, 0.0f});

        const auto handle = PlayClip(tweens, *parent, ClipOf({FloatTrack("component/TransformComponent/x", {Key(0.0f, 0.0f), Key(1.0f, 100.0f)})}));
        EXPECT_EQ(Require(parent->GetComponent<TransformComponent>()).GetWorldPlacement().corner.x, 0.0f);

        tweens.Advance(0.5f);
        const TransformComponent& moved = Require(parent->GetComponent<TransformComponent>());
        EXPECT_EQ(moved.GetPosition2D().x, 50.0f);
        EXPECT_EQ(moved.GetWorldPlacement().corner.x, 50.0f) << "a write that tells no component would leave the old world matrix";
        EXPECT_EQ(Require(child->GetComponent<TransformComponent>()).GetWorldPlacement().corner.x, 55.0f);
    }

    TEST_F(ClipPlayTest, ANestedPathFindsTheChildByNameAndANestedPropertyByItsPath) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> a = ProbeNode("a");
        const IntrusivePtr<SceneNode> twin = ProbeNode("a");  // the first child of a name is the one
        const IntrusivePtr<SceneNode> b = ProbeNode("b", a.Get());
        ClipBindReport report;
        const auto handle = PlayClip(tweens, *_root,
                                     ClipOf({FloatTrack("child/a/child/b/component/ClipProbe/inner.depth", {Key(0.0f, 0.0f), Key(1.0f, 4.0f)}),
                                             Track("child/a/component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, 0.0f, 0.0f), OffsetKey(1.0f, 2.0f, 4.0f)})}),
                                     {}, &report);
        EXPECT_EQ(report.resolved, 2U);
        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(b)._inner.depth, 2.0f);
        EXPECT_EQ(Probe(a)._offset.y, 2.0f);
        EXPECT_EQ(Probe(a)._offset.x, 1.0f);
        EXPECT_EQ(Probe(twin)._offset.y, 0.0f);
        ASSERT_FALSE(Probe(a).written.empty());
        EXPECT_EQ(Probe(a).written.back(), "offset") << "the component is told the top-level field";
        ASSERT_FALSE(Probe(b).written.empty());
        EXPECT_EQ(Probe(b).written.back(), "inner") << "a nested property is told by its top-level field";
    }

    TEST_F(ClipPlayTest, ASeekBackAndForthEqualsAFreshPlayToThatTime) {
        AnimationClip clip = EveryKind();
        clip.repeat = 2;
        clip.yoyo = true;
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        const auto handle = PlayClip(tweens, *node, clip);

        for (const float time : {1.75f, 0.25f, 1.25f, 0.0625f, 0.5f, 1.0f, 0.75f, 1.5f, 0.25f}) {
            SCOPED_TRACE(time);
            ASSERT_TRUE(handle->Seek(time));
            EXPECT_EQ(SnapshotOf(Probe(node)), AfterAPlay(clip, time));
        }
    }

    TEST_F(ClipPlayTest, ARepeatWithAYoyoRunsBackAndALoopRunsUntilItIsCancelled) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        AnimationClip clip = ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)})});
        clip.repeat = 2;
        clip.yoyo = true;
        const auto handle = PlayClip(tweens, *node, clip);
        tweens.Advance(1.0f);
        EXPECT_EQ(Probe(node)._speed, 8.0f);
        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(node)._speed, 4.0f) << "the second run goes back";
        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(node)._speed, 0.0f);
        EXPECT_TRUE(handle->IsFinished());

        clip.loop = true;
        clip.repeat = 1;
        ScopedTween loop(PlayClip(tweens, *node, clip));
        for (int frame = 0; frame < 40; ++frame) {
            tweens.Advance(kFrame);
        }
        EXPECT_EQ(tweens.GetActiveCount(), 1U) << "a loop never ends by itself";
        EXPECT_EQ(loop.Get()->GetFrameClass(), AnimationFrameClass::DecorativeLoop);
        loop.Reset();
        EXPECT_EQ(tweens.GetActiveCount(), 0U);
    }

    TEST_F(ClipPlayTest, AnAwaitOfAPlayedClipCompletesWhenItEnds) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        Vector<TweenResult> results;
        Task<void> task = AwaitHandle(PlayClip(tweens, *node, EveryKind()), results);
        task.Resume();
        tweens.Advance(0.5f);
        EXPECT_TRUE(results.empty());
        tweens.Advance(0.5f);
        ASSERT_EQ(results.size(), 1U);
        EXPECT_EQ(results[0], TweenResult::Completed);
    }

    TEST_F(ClipPlayTest, ACancelStopsTheWritesAndRunsOnlyTheCancelCallback) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        int completed = 0;
        int cancelled = 0;
        const auto handle = PlayClip(tweens, *node, EveryKind(), {.onComplete = [&completed] { ++completed; }, .onCancel = [&cancelled] { ++cancelled; }});
        tweens.Advance(0.5f);
        handle->Cancel();
        tweens.Advance(1.0f);
        EXPECT_EQ(Probe(node)._speed, 4.0f);
        EXPECT_EQ(cancelled, 1);
        EXPECT_EQ(completed, 0);
    }

    TEST_F(ClipPlayTest, ADelayHoldsTheClipBackAndAnAllSkippedClipCompletesAtOnce) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        int completed = 0;
        const auto delayed = PlayClip(tweens, *node, EveryKind(), {.delay = 0.5f});
        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(node)._speed, 0.0f);
        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(node)._speed, 4.0f);

        ClipBindReport report;
        const auto empty = PlayClip(tweens, *node, ClipOf({FloatTrack("component/Nope/x", {Key(0.0f, 1.0f)})}), {.onComplete = [&completed] { ++completed; }, .name = kClipName}, &report);
        EXPECT_EQ(report.resolved, 0U);
        EXPECT_EQ(report.skipped, 1U);
        tweens.Advance(kFrame);
        EXPECT_EQ(completed, 1);
        EXPECT_TRUE(empty->IsFinished());
    }

    TEST_F(ClipPlayTest, EveryReasonATrackIsSkippedIsOneLoggedErrorAndTheRestOfTheClipPlays) {
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        node->AddComponent(New<ClipUnlisted>());
        struct Case {
            const char* path;
            ClipTrackKind kind;
            const char* reason;
        };
        const Case cases[] = {
            {"nonsense", ClipTrackKind::Float, "the path must be"},
            {"child/ghost/component/ClipProbe/speed", ClipTrackKind::Float, "there is no child 'ghost'"},
            {"component/ClipProbeOther/speed", ClipTrackKind::Float, "the node has no component 'ClipProbeOther'"},
            {"component/ClipUnlisted/speed", ClipTrackKind::Float, "the type 'ClipUnlisted' is not registered"},
            {"component/ClipProbe/ghost", ClipTrackKind::Float, "ghost"},
            {"component/ClipProbe/list[0]", ClipTrackKind::Float, "not fixed"},
            {"component/ClipProbe/count", ClipTrackKind::Float, "not of the type"},
            {"component/ClipProbe/speed", ClipTrackKind::Bool, "not of the type"},
            {"component/ClipProbe/locked", ClipTrackKind::Float, "readonly"},
            {"component/ClipProbe/secret", ClipTrackKind::Float, "hidden"},
        };
        AnimationClip clip;
        for (const Case& item : cases) {
            clip.tracks.push_back(Track(item.path, item.kind, {Key(0.0f, 1.0f), Key(1.0f, 2.0f)}));
        }
        clip.tracks.push_back(Track("component/ClipProbe/speed", ClipTrackKind::Float, {}));
        clip.tracks.push_back(FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}));

        const LogRecorder log;
        TweenManager tweens;
        ClipBindReport report;
        const auto handle = PlayClip(tweens, *node, clip, {.name = kClipName}, &report);
        LogEvent::Flush();

        EXPECT_EQ(report.resolved, 1U);
        EXPECT_EQ(report.skipped, std::size(cases) + 1);
        for (size_t i = 0; i < std::size(cases); ++i) {
            SCOPED_TRACE(cases[i].path);
            const String track = Format("track {} ('{}')", i, cases[i].path);
            EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'PlayTestClip'", StringView(track.data(), track.size()), cases[i].reason}), 1U);
        }
        EXPECT_EQ(log.Count(LogLevel::Error, {"has no key"}), 1U);
        EXPECT_EQ(log.Count(LogLevel::Error, {"Clip 'PlayTestClip'"}), std::size(cases) + 1);

        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(node)._speed, 4.0f) << "the track that resolves plays";
    }

    TEST_F(ClipPlayTest, AValueOutsideTheRangeOfAFieldIsRefusedInSilence) {
        TweenManager tweens;
        const IntrusivePtr<SceneNode> node = ProbeNode("A");
        const LogRecorder log;
        const auto handle = PlayClip(tweens, *node, ClipOf({FloatTrack("component/ClipProbe/bounded", {Key(0.0f, 0.0f), Key(1.0f, 20.0f)})}), {.name = kClipName});
        tweens.Advance(0.25f);
        EXPECT_EQ(Probe(node)._bounded, 5.0f);
        tweens.Advance(0.5f);
        EXPECT_EQ(Probe(node)._bounded, 5.0f) << "past the range of 0 to 10 the write is refused and the field keeps what it had";
        EXPECT_EQ(Probe(node).written.size(), 2U) << "the first two writes (0 and 5) were in range; the component is told of those only";
        LogEvent::Flush();
        EXPECT_EQ(log.Count(LogLevel::Error, {"PlayTestClip"}), 0U);
    }

    TEST_F(ClipPlayTest, AComponentRemovedFromItsNodeOrANodeDestroyedMidPlayIsWrittenToHarmlessly) {
        TweenManager tweens;
        IntrusivePtr<SceneNode> node = ProbeNode("A");
        node->AddComponent(New<TransformComponent>());
        const IntrusivePtr<ClipProbe> probe = node->GetComponent<ClipProbe>();
        const IntrusivePtr<TransformComponent> transform = node->GetComponent<TransformComponent>();
        const auto handle = PlayClip(
            tweens, *node, ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}), FloatTrack("component/TransformComponent/x", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)})}));
        tweens.Advance(kFrame);

        node->RemoveComponent(PoolString::Intern(ClipProbe::GetStaticTypeName()));
        tweens.Advance(kFrame);
        EXPECT_EQ(probe->_speed, 4.0f) << "the clip still holds the component it bound";

        _root->RemoveChild(node.Get());
        node.Reset();
        tweens.Advance(kFrame);
        EXPECT_EQ(probe->_speed, 6.0f);
        EXPECT_EQ(transform->GetPosition2D().x, 6.0f);
        tweens.Advance(kFrame);
        EXPECT_TRUE(handle->IsFinished());
    }

    TEST_F(ClipPlayTest, AdvanceAndSeekOfABoundClipAllocateNothing) {
        TweenManager tweens;
        IntrusivePtr<SceneNode> node = ProbeNode("A");
        node->AddComponent(New<TransformComponent>());
        Probe(node).recording = false;
        AnimationClip clip = EveryKind();
        clip.tracks.push_back(FloatTrack("component/TransformComponent/x", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}));
        clip.loop = true;
        clip.yoyo = true;
        const auto handle = PlayClip(tweens, *node, clip);
        // The timeline makes the order of its first backward leg once, when it first runs one
        EXPECT_TRUE(handle->Seek(1.5f));
        tweens.Advance(kFrame);

        ExpectNoAllocations([&] {
            for (int frame = 0; frame < 16; ++frame) {
                tweens.Advance(kFrame);
            }
            EXPECT_TRUE(handle->Seek(0.5f));
            EXPECT_TRUE(handle->Seek(3.0f));
            EXPECT_TRUE(handle->Seek(0.25f));
        });
    }

}  // namespace BECore::Tests
