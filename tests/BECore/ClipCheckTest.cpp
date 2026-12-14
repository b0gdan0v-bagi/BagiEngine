// CheckClip (BECore/Clips/ClipPlayer): the binding of PlayClip run without playing.

#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipTestHelpers.h>
#include <BECore/ClipTestTypes.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/LogRecorder.h>
#include <Common/Printers.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using namespace ClipTest;

    namespace {

        constexpr StringView kClipName = "CheckTestClip";
        constexpr const char* kScenesXml = R"(<SceneManager><scenes><scene type="Scene" name="Main"/></scenes></SceneManager>)";

        IntrusivePtr<SceneNode> NodeWithProbe(SceneNode& parent, StringView name) {
            IntrusivePtr<SceneNode> node = parent.AddChild(PoolString::Intern(name));
            node->AddComponent(New<ClipProbe>());
            return node;
        }

        AnimationClip SpeedClip(StringView path) {
            return ClipOf({FloatTrack(path, {Key(0.0f, 0.0f), Key(1.0f, 8.0f)})});
        }

    }  // namespace

    class ClipCheckTest : public ::testing::Test {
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

        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneNode> _root;
    };

    TEST_F(ClipCheckTest, AClipWhoseTracksAllResolveHasNoFault) {
        const IntrusivePtr<SceneNode> a = NodeWithProbe(*_root, "a");
        NodeWithProbe(*a, "b");
        const AnimationClip clip = ClipOf({FloatTrack("child/a/component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}),
                                           FloatTrack("child/a/child/b/component/ClipProbe/inner.depth", {Key(0.0f, 0.0f), Key(1.0f, 4.0f)}),
                                           Track("child/a/component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.0f, false), FlagKey(0.5f, true)}),
                                           Track("child/a/component/ClipProbe/tint", ClipTrackKind::Color, {TintKey(0.0f, Color{0, 0, 0, 255})}),
                                           Track("child/a/component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, 1.0f, 2.0f)})});
        EXPECT_TRUE(CheckClip(*_root, clip).empty());
        EXPECT_TRUE(CheckClip(*_root, AnimationClip{}).empty());
    }

    TEST_F(ClipCheckTest, EachReasonATrackIsSkippedIsOneFaultWithTheTextPlayClipLogs) {
        AnimationClip clip;
        const Vector<RefusedTrackCase> cases = RefusedTrackCases();
        for (const RefusedTrackCase& item : cases) {
            clip.tracks.push_back(Track(item.path, item.kind, {Key(0.0f, 1.0f), Key(1.0f, 2.0f)}));
        }
        clip.tracks.push_back(Track("component/ClipProbe/speed", ClipTrackKind::Float, {}));
        clip.tracks.push_back(FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}));
        const IntrusivePtr<SceneNode> host = NodeWithProbe(*_root, "Host");
        host->AddComponent(New<ClipUnlisted>());

        const Vector<ClipTrackFault> faults = CheckClip(*host, clip);
        ASSERT_EQ(faults.size(), cases.size() + 1);

        const LogRecorder log;
        TweenManager tweens;
        ClipBindReport report;
        const auto handle = PlayClip(tweens, *host, clip, {.name = kClipName}, &report);
        LogEvent::Flush();
        EXPECT_EQ(report.skipped, faults.size());

        for (size_t i = 0; i < faults.size(); ++i) {
            const ClipTrackFault& fault = At(faults, i);
            SCOPED_TRACE(fault.path.c_str());
            EXPECT_EQ(fault.track, i) << "in track order";
            EXPECT_EQ(fault.path, At(clip.tracks, i).path);
            EXPECT_FALSE(fault.reason.empty());
            const String line = Format("Clip '{}': track {} ('{}'): {}", kClipName, fault.track, fault.path, fault.reason);
            EXPECT_EQ(log.Count(LogLevel::Error, {StringView(line.data(), line.size())}), 1U) << "the fault is the reason PlayClip logs";
            if (i < cases.size()) {
                EXPECT_NE(fault.reason.find(cases[i].reason), String::npos) << fault.reason.c_str();
            } else {
                EXPECT_EQ(fault.reason, "the track has no key");
            }
        }
    }

    TEST_F(ClipCheckTest, ANodeBelowAChildIsFoundAndAnAbsentOneIsAFault) {
        const IntrusivePtr<SceneNode> a = NodeWithProbe(*_root, "a");
        NodeWithProbe(*a, "b");
        EXPECT_TRUE(CheckClip(*_root, SpeedClip("child/a/child/b/component/ClipProbe/speed")).empty());

        const Vector<ClipTrackFault> faults = CheckClip(*_root, SpeedClip("child/a/child/c/component/ClipProbe/speed"));
        ASSERT_EQ(faults.size(), 1U);
        EXPECT_EQ(At(faults, 0).reason, "there is no child 'c'");
    }

    TEST_F(ClipCheckTest, ATreeTakenOutOfItsSceneIsCheckedLikeAnyOther) {
        const IntrusivePtr<SceneNode> a = NodeWithProbe(*_root, "a");
        const IntrusivePtr<SceneNode> b = NodeWithProbe(*a, "b");
        _root->RemoveChild(a.Get());
        EXPECT_TRUE(CheckClip(*a, SpeedClip("child/b/component/ClipProbe/speed")).empty());
        EXPECT_EQ(CheckClip(*a, SpeedClip("child/c/component/ClipProbe/speed")).size(), 1U);
    }

    TEST_F(ClipCheckTest, ItWritesNothingAndLogsNothing) {
        const IntrusivePtr<SceneNode> node = NodeWithProbe(*_root, "A");
        ClipProbe& probe = Require(node->GetComponent<ClipProbe>());
        probe._speed = 3.0f;
        const int32_t holders = probe.GetRefCount();
        const AnimationClip clip = ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f), Key(1.0f, 8.0f)}), FloatTrack("component/ClipProbe/ghost", {Key(0.0f, 0.0f)})});

        const LogRecorder log;
        EXPECT_EQ(CheckClip(*node, clip).size(), 1U);
        LogEvent::Flush();
        EXPECT_EQ(probe._speed, 3.0f);
        EXPECT_TRUE(probe.written.empty());
        EXPECT_EQ(log.Count(LogLevel::Error, {""}), 0U);
        EXPECT_EQ(probe.GetRefCount(), holders) << "the check holds no component past its return";
    }

}  // namespace BECore::Tests
