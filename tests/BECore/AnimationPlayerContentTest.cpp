// AnimationPlayerComponent in content: node files, instances with overrides, the save of an instance and content_validate.
// No format of its own is involved: the component and its embedded clip are reflected fields, and these cases pin that the existing readers,
// the override merge and the diff of a save carry them.

#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipEventLog.h>
#include <BECore/ClipTestHelpers.h>
#include <BECore/ClipTestTypes.h>
#include <BECore/Clips/ClipPlayer.h>
#include <BECore/ContentValidateFixture.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Logger/LogEvent.h>
#include <BECore/Reflection/PropertyAccess.h>
#include <BECore/Reflection/TypedRef.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/AnimationPlayerComponent.h>
#include <BECore/Scene/SceneLoader.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <Common/LogRecorder.h>
#include <Common/Require.h>
#include <Common/SceneTestSupport.h>

namespace BECore::Tests {

    using namespace ClipTest;

    namespace {

        // Frame times and key times are powers of two, so the numbers a clip writes are exact
        constexpr float kFrame = 0.25f;

        // Writes the probe's `speed` from 0 to `top` in one second: `top` / 4 in the first frame
        String RampTracks(int top) {
            return Format(R"(<tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/><key time="1" value="{}"/></keys></track></tracks>)", top);
        }

        String ClipElement(int top) {
            return Format("<clip>{}</clip>", RampTracks(top));
        }

        String PlayerElement(StringView attributes, StringView body = {}) {
            return Format(R"(<component type="AnimationPlayerComponent" {}>{}</component>)", attributes, body);
        }

        String ProbeAnd(StringView player) {
            return Format(R"(<component type="ClipProbe"/>{})", player);
        }

        String Reference(StringView file, StringView name, StringView body = {}) {
            return Format(R"(<node ref="nodes/{}" name="{}">{}</node>)", file, name, body);
        }

        String OverrideOf(StringView player) {
            return Format("<components>{}</components>", player);
        }

        PropertyValue Num(double value) {
            return PropertyValue(std::in_place_type<double>, value);
        }

    }  // namespace

    class AnimationPlayerContentTest : public ContentValidateFixture {
    protected:
        void OnFileSystemReady() override {
            // The component reads the program's config manager, which the test replaces by one over its own root
            UniquePtr<ConfigManager> mine = MakeUnique<ConfigManager>(_fileSystem);
            mine->Initialize();
            _original = EngineEnvironment::UseConfigManager(std::move(mine));
            _swapped = true;
        }

        void TearDown() override {
            CoreManager::GetTweens().Clear();
            _manager.Reset();
            if (_swapped) {
                const UniquePtr<ConfigManager> mine = EngineEnvironment::UseConfigManager(std::move(_original));
            }
            ContentValidateFixture::TearDown();
        }

        void WriteClipConfig(const char* name, StringView tracks) const {
            Write(Format("config/{}.xml", name).c_str(), Format("<Clip>{}</Clip>", tracks));
        }

        IntrusivePtr<SceneNode> NodeNamed(StringView name) const {
            for (const IntrusivePtr<SceneNode>& node : Require(_active).GetRootNode().GetChildren()) {
                if (node->GetName().ToStringView() == name) {
                    return node;
                }
            }
            ADD_FAILURE() << "no node " << String(name).c_str();
            return {};
        }

        static AnimationPlayerComponent& Player(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<AnimationPlayerComponent>());
        }

        static float SpeedOf(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<ClipProbe>())._speed;
        }

        static void Frames(int count) {
            for (int frame = 0; frame < count; ++frame) {
                CoreManager::GetTweens().Advance(kFrame);
            }
        }

        /// A write of a field by name as `scene_set` does it
        static bool Write(AnimationPlayerComponent& player, StringView field, const PropertyValue& value) {
            const auto written = SetProperty(TypedRef::Of(player), field, value, {.allowInterning = true});
            if (written.has_value()) {
                player.OnPropertyWritten(field.substr(0, field.find_first_of(".[")));
            }
            return written.has_value();
        }

        using ContentValidateFixture::Write;

        UniquePtr<ConfigManager> _original;
        bool _swapped = false;
    };

    TEST_F(AnimationPlayerContentTest, ANodeFileWithAnEmbeddedClipPlaysAtTheLoadAndWritesItsField) {
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement("", ClipElement(8))));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser"/>)"));
        const IntrusivePtr<SceneNode> node = NodeNamed("Pulser");
        EXPECT_TRUE(Player(node).IsPlaying());
        EXPECT_EQ(SpeedOf(node), 0.0f);
        Frames(1);
        EXPECT_EQ(SpeedOf(node), 2.0f);
    }

    TEST_F(AnimationPlayerContentTest, ANodeFileThatNamesAClipConfigPlaysIt) {
        WriteClipConfig("Ramp", RampTracks(8));
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement(R"(clipName="Ramp")")));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser"/>)"));
        const IntrusivePtr<SceneNode> node = NodeNamed("Pulser");
        EXPECT_TRUE(Player(node).IsPlaying());
        Frames(1);
        EXPECT_EQ(SpeedOf(node), 2.0f);
    }

    TEST_F(AnimationPlayerContentTest, AClipNamedLikeANodeFileIsPlayed) {
        WriteClipConfig("Blink", RampTracks(8));
        WriteNodeFile("Blink", ProbeAnd(PlayerElement(R"(clipName="Blink")")));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Blink"/>)"));
        const IntrusivePtr<SceneNode> node = NodeNamed("Blink");
        Frames(1);
        EXPECT_EQ(SpeedOf(node), 2.0f);
    }

    TEST_F(AnimationPlayerContentTest, AnInstanceOverridesTheSpeedTheNameTheWholeClipOrPatchesTheSpeed) {
        WriteClipConfig("Ramp", RampTracks(8));
        WriteClipConfig("Slow", RampTracks(4));
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement(R"(clipName="Ramp")")));
        const String nodes =
            Format("{}{}{}{}{}", Reference("Pulser", "Plain"), Reference("Pulser", "Fast", OverrideOf(PlayerElement(R"(speed="2")"))),
                   Reference("Pulser", "Other", OverrideOf(PlayerElement(R"(clipName="Slow")"))), Reference("Pulser", "Embedded", OverrideOf(PlayerElement(R"(clipName="")", ClipElement(16)))),
                   Reference("Pulser", "Patched", R"(<patch-set at-path="components[type=AnimationPlayerComponent]" speed="4"/>)"));
        ASSERT_NO_FATAL_FAILURE(Start(nodes));

        Frames(1);
        EXPECT_EQ(SpeedOf(NodeNamed("Plain")), 2.0f);
        EXPECT_EQ(SpeedOf(NodeNamed("Fast")), 4.0f) << "a speed written whole";
        EXPECT_EQ(SpeedOf(NodeNamed("Other")), 1.0f) << "another config";
        EXPECT_EQ(SpeedOf(NodeNamed("Embedded")), 4.0f) << "a reference turned into a clip of the instance";
        EXPECT_EQ(SpeedOf(NodeNamed("Patched")), 8.0f);
    }

    TEST_F(AnimationPlayerContentTest, ASavedInstanceWithAnEditedClipWritesItsTracksWholeAndLoadsBackEqual) {
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement("", ClipElement(8))));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser" name="Pulser"/>)"));
        const IntrusivePtr<SceneNode> live = NodeNamed("Pulser");
        ASSERT_TRUE(Write(Player(live), "clip.tracks[0].keys[1].value", Num(16.0)));
        ASSERT_TRUE(Write(Player(live), "clip.loop", PropertyValue(std::in_place_type<bool>, true)));

        NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
        pugi::xml_document saved;
        pugi::xml_node nodesEl = saved.append_child("nodes");
        String reason;
        ASSERT_TRUE(BuildNodeReference(*live, loader, nodesEl, reason)) << reason.c_str();
        const String text = XmlText(nodesEl);
        // A track and a key have no name to select them by, so the tracks go whole inside one patch of the clip: no patch of a single track or key
        const pugi::xml_node patch = nodesEl.first_child().child("components").child("component").child("patch-set");
        EXPECT_STREQ(patch.attribute("at-path").value(), "clip") << text.c_str();
        EXPECT_FALSE(patch.next_sibling()) << text.c_str();
        EXPECT_EQ(text.find("keys["), String::npos) << text.c_str();

        pugi::xml_document scene;
        ASSERT_TRUE(scene.load_string(SceneConfigText(XmlText(nodesEl.first_child())).c_str()));
        const IntrusivePtr<SceneManager> reloaded = LoadSceneManager(XmlNode{scene.document_element()}, loader);
        ASSERT_TRUE(reloaded);
        reloaded->Initialize();
        const IntrusivePtr<SceneNode> again = Require(reloaded->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front();
        EXPECT_EQ(ComponentTexts(*again), ComponentTexts(*live));
        EXPECT_TRUE(again->GetComponent<AnimationPlayerComponent>()->_clip.loop);
        CoreManager::GetTweens().Advance(kFrame);
        EXPECT_EQ(SpeedOf(again), 4.0f);
    }

    TEST_F(AnimationPlayerContentTest, ContentValidateIsQuietForAClipThatResolves) {
        WriteClipConfig("Ramp", RampTracks(8));
        WriteNodeFile("ByName", ProbeAnd(PlayerElement(R"(clipName="Ramp")")));
        WriteNodeFile("Embedded", ProbeAnd(PlayerElement("", ClipElement(8))));
        ASSERT_NO_FATAL_FAILURE(Start(Format("{}{}", Reference("ByName", "ByName"), Reference("Embedded", "Embedded"))));
        EXPECT_TRUE(BriefsOf(Validate()).empty());
    }

    TEST_F(AnimationPlayerContentTest, ContentValidateNamesTheNodeTheFieldAndTheTrackOfAClipThatDoesNotResolve) {
        constexpr const char* kGhostTrack = R"(<tracks><track path="component/ClipProbe/ghost" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks>)";
        WriteClipConfig("Bad", kGhostTrack);
        WriteClipConfig(
            "Mixed",
            R"(<tracks><track path="component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track><track path="child/ghost/component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks>)");
        WriteNodeFile("ByName", ProbeAnd(PlayerElement(R"(clipName="Bad")")));
        WriteNodeFile("Mixed", ProbeAnd(PlayerElement(R"(clipName="Mixed")")));
        WriteNodeFile("Embedded", ProbeAnd(PlayerElement("", Format("<clip>{}</clip>", kGhostTrack))));
        ASSERT_NO_FATAL_FAILURE(Start(Format("{}{}{}", Reference("ByName", "ByName"), Reference("Mixed", "Mixed"), Reference("Embedded", "Embedded"))));

        LogEvent::Flush();
        const LogRecorder log;
        const ContentValidateAnswer answer = Validate();
        LogEvent::Flush();
        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Component ByName|AnimationPlayerComponent|clipName", "Error Component Mixed|AnimationPlayerComponent|clipName",
                                                    "Error Component Embedded|AnimationPlayerComponent|clip"}));
        EXPECT_NE(MessageOf(answer, "Error Component ByName|AnimationPlayerComponent|clipName").find("track 0 ('component/ClipProbe/ghost'): "), String::npos);
        EXPECT_NE(MessageOf(answer, "Error Component Mixed|AnimationPlayerComponent|clipName").find("track 1 ('child/ghost/component/ClipProbe/speed'): there is no child 'ghost'"), String::npos);
        EXPECT_NE(MessageOf(answer, "Error Component Embedded|AnimationPlayerComponent|clip").find("track 0 ('component/ClipProbe/ghost'): "), String::npos);
        EXPECT_EQ(log.Count(LogLevel::Error, {""}), 0U) << "the check logs nothing";
    }

    TEST_F(AnimationPlayerContentTest, ContentValidateReportsAMissingConfigAndOneTheLoaderRefuses) {
        Write("config/Refused.xml", R"(<Clip repat="3"><tracks/></Clip>)");
        WriteNodeFile("Missing", ProbeAnd(PlayerElement(R"(clipName="NoSuchClip")")));
        WriteNodeFile("Refused", ProbeAnd(PlayerElement(R"(clipName="Refused")")));
        WriteNodeFile("Nothing", ProbeAnd(PlayerElement("")));
        ASSERT_NO_FATAL_FAILURE(Start(Format("{}{}{}", Reference("Missing", "Missing"), Reference("Refused", "Refused"), Reference("Nothing", "Nothing"))));

        LogEvent::Flush();
        const LogRecorder log;
        const ContentValidateAnswer answer = Validate();
        LogEvent::Flush();
        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Component Missing|AnimationPlayerComponent|clipName", "Error Component Refused|AnimationPlayerComponent|clipName",
                                                    "Warning Component Nothing|AnimationPlayerComponent|clip"}));
        EXPECT_NE(MessageOf(answer, "Error Component Missing|AnimationPlayerComponent|clipName").find("Clip 'NoSuchClip'"), String::npos);
        EXPECT_NE(MessageOf(answer, "Error Component Refused|AnimationPlayerComponent|clipName").find("Clip 'Refused': "), String::npos);
        EXPECT_NE(MessageOf(answer, "Error Component Refused|AnimationPlayerComponent|clipName").find("repat"), String::npos);
        EXPECT_EQ(log.Count(LogLevel::Error, {""}), 0U) << "the check logs nothing";
    }

    TEST_F(AnimationPlayerContentTest, AClipThatNamesAChildTheInstanceLostIsAFindingAtTheInstance) {
        Write("config/nodes/Pair.xml",
              Format(R"(<node name="Pair" contentVersion="{}"><components>{}</components>
  <children><node name="Part"><components><component type="ClipProbe"/></components></node></children></node>)",
                     kContentVersion,
                     ProbeAnd(PlayerElement("", R"(<clip><tracks><track path="child/Part/component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks></clip>)"))));
        ASSERT_NO_FATAL_FAILURE(Start(Format("{}{}", Reference("Pair", "Whole"), Reference("Pair", "Cut", R"(<patch-remove at-path="children[Part]"/>)"))));
        const ContentValidateAnswer answer = Validate();
        ASSERT_EQ(BriefsOf(answer), Vector<String>{"Error Component Cut|AnimationPlayerComponent|clip"});
        EXPECT_NE(MessageOf(answer, "Error Component Cut|AnimationPlayerComponent|clip").find("there is no child 'Part'"), String::npos);
    }

    TEST_F(AnimationPlayerContentTest, ANodeFileWithEventsAndSubTracksPlaysFiresOnceAndASubscriberMayStopIt) {
        WriteClipConfig("Ramp", RampTracks(8));
        constexpr const char* kClip = R"(<clip><events><event name="Hit" time="0.5" value="3"/></events><subTracks><subTrack clip="Ramp" start="0.25"/></subTracks></clip>)";
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement("", kClip)));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser"/>)"));
        const IntrusivePtr<SceneNode> node = NodeNamed("Pulser");
        EventLog log;

        Frames(2);
        EXPECT_EQ(SpeedOf(node), 2.0f) << "the nested ramp starts at 0.25: a quarter of its run at 0.5";
        ASSERT_EQ(log.heard.size(), 1U);
        EXPECT_EQ(log.heard[0].name, "Hit"_intern);
        EXPECT_EQ(log.heard[0].value, 3.0f);
        EXPECT_EQ(log.heard[0].node, "Pulser"_intern);
        EXPECT_EQ(log.heard[0].clip, "<embedded>"_intern);
        Frames(1);
        EXPECT_EQ(SpeedOf(node), 4.0f) << "0.75 seconds: half of the nested run";
        EXPECT_EQ(log.heard.size(), 1U);

        Player(node).Play();
        log.then = [&] { Player(node).Stop(); };
        Frames(2);
        EXPECT_EQ(log.heard.size(), 2U);
        const float stopped = SpeedOf(node);
        Frames(4);
        EXPECT_EQ(log.heard.size(), 2U);
        EXPECT_EQ(SpeedOf(node), stopped) << "Stop() inside the handler ended the clip, nested part included";
        EXPECT_FALSE(Player(node).IsPlaying());
    }

    TEST_F(AnimationPlayerContentTest, ASavedInstanceWithEditedEventsAndSubTracksLoadsBackEqualAndAListWithNoKeyGoesWhole) {
        WriteClipConfig("Ramp", RampTracks(8));
        constexpr const char* kClip = R"(<clip><events><event name="Hit" time="0.5" value="3"/></events><subTracks><subTrack clip="Ramp" start="0.25"/></subTracks></clip>)";
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement(R"(playOnStart="false")", kClip)));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser" name="Pulser"/>)"));
        const IntrusivePtr<SceneNode> live = NodeNamed("Pulser");
        ASSERT_TRUE(Write(Player(live), "clip.events[0].value", Num(5.0)));
        ASSERT_TRUE(Write(Player(live), "clip.subTracks[0].speed", Num(2.0)));

        NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
        pugi::xml_document saved;
        pugi::xml_node nodesEl = saved.append_child("nodes");
        String reason;
        ASSERT_TRUE(BuildNodeReference(*live, loader, nodesEl, reason)) << reason.c_str();
        const String text = XmlText(nodesEl);
        // An event is told by its name, so one patch names it; a sub-track has no name and goes whole inside one patch of the clip
        EXPECT_NE(text.find(R"(at-path="clip.events[Hit]")"), String::npos) << text.c_str();
        EXPECT_NE(text.find(R"(<patch-set at-path="clip"><subTracks>)"), String::npos) << text.c_str();
        EXPECT_EQ(text.find("subTracks["), String::npos) << text.c_str();

        pugi::xml_document scene;
        ASSERT_TRUE(scene.load_string(SceneConfigText(XmlText(nodesEl.first_child())).c_str()));
        const IntrusivePtr<SceneManager> reloaded = LoadSceneManager(XmlNode{scene.document_element()}, loader);
        ASSERT_TRUE(reloaded);
        reloaded->Initialize();
        const IntrusivePtr<SceneNode> again = Require(reloaded->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front();
        EXPECT_EQ(ComponentTexts(*again), ComponentTexts(*live));
        const AnimationClip& clip = again->GetComponent<AnimationPlayerComponent>()->_clip;
        ASSERT_EQ(clip.events.size(), 1U);
        EXPECT_EQ(clip.events[0].value, 5.0f);
        ASSERT_EQ(clip.subTracks.size(), 1U);
        EXPECT_EQ(clip.subTracks[0].speed, 2.0f);
        EXPECT_EQ(clip.subTracks[0].clip, "Ramp");
    }

    TEST_F(AnimationPlayerContentTest, ASavedInstanceWithParticleAndSoundSubTracksWritesThemWholeAndLoadsBackEqual) {
        constexpr const char* kClip =
            R"(<clip><subTracks><subTrack kind="Particle" target="child/Sparks" start="0.5" length="1"/><subTrack kind="Sound" target="sounds/Blip.wav" start="0.25" volume="0.8"/></subTracks></clip>)";
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement(R"(playOnStart="false")", kClip)));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser" name="Pulser"/>)"));
        const IntrusivePtr<SceneNode> live = NodeNamed("Pulser");
        ASSERT_TRUE(Write(Player(live), "clip.subTracks[0].length", Num(2.0)));
        ASSERT_TRUE(Write(Player(live), "clip.subTracks[1].volume", Num(0.5)));

        NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
        pugi::xml_document saved;
        pugi::xml_node nodesEl = saved.append_child("nodes");
        String reason;
        ASSERT_TRUE(BuildNodeReference(*live, loader, nodesEl, reason)) << reason.c_str();
        const String text = XmlText(nodesEl);
        EXPECT_NE(text.find(R"(<patch-set at-path="clip"><subTracks>)"), String::npos) << text.c_str();
        EXPECT_EQ(text.find("subTracks["), String::npos) << text.c_str();

        pugi::xml_document scene;
        ASSERT_TRUE(scene.load_string(SceneConfigText(XmlText(nodesEl.first_child())).c_str()));
        const IntrusivePtr<SceneManager> reloaded = LoadSceneManager(XmlNode{scene.document_element()}, loader);
        ASSERT_TRUE(reloaded);
        reloaded->Initialize();
        const IntrusivePtr<SceneNode> again = Require(reloaded->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front();
        EXPECT_EQ(ComponentTexts(*again), ComponentTexts(*live));
        const AnimationClip& clip = again->GetComponent<AnimationPlayerComponent>()->_clip;
        ASSERT_EQ(clip.subTracks.size(), 2U);
        EXPECT_EQ(clip.subTracks[0].kind, ClipSubTrackKind::Particle);
        EXPECT_EQ(clip.subTracks[0].target, "child/Sparks");
        EXPECT_EQ(clip.subTracks[0].length, 2.0f);
        EXPECT_EQ(clip.subTracks[1].kind, ClipSubTrackKind::Sound);
        EXPECT_EQ(clip.subTracks[1].target, "sounds/Blip.wav");
        EXPECT_EQ(clip.subTracks[1].volume, 0.5f);
    }

    TEST_F(AnimationPlayerContentTest, ContentValidateNamesTheTargetOfAParticleAndASoundSubTrackThatDoNotResolve) {
        constexpr const char* kClip = R"(<clip><subTracks><subTrack kind="Particle" target="child/Ghost" length="1"/><subTrack kind="Sound" target="no/such/Sound.wav"/></subTracks></clip>)";
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement(R"(playOnStart="false")", kClip)));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser"/>)"));
        const ContentValidateAnswer answer = Validate();
        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Component Pulser|AnimationPlayerComponent|clip", "Error Component Pulser|AnimationPlayerComponent|clip"}));
        ASSERT_EQ(answer.findings.size(), 2U);
        EXPECT_NE(answer.findings[0].message.find("sub-track 0 ('child/Ghost'): there is no child 'Ghost'"), String::npos) << answer.findings[0].message.c_str();
        EXPECT_NE(answer.findings[1].message.find("sub-track 1 ('no/such/Sound.wav'): there is no such sound file"), String::npos) << answer.findings[1].message.c_str();
    }

    TEST_F(AnimationPlayerContentTest, EventsThatShareANameAreWrittenWholeAndLoadBackEqual) {
        constexpr const char* kClip = R"(<clip><events><event name="Hit" time="0.25"/><event name="Hit" time="0.5"/></events></clip>)";
        WriteNodeFile("Pulser", ProbeAnd(PlayerElement(R"(playOnStart="false")", kClip)));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Pulser" name="Pulser"/>)"));
        const IntrusivePtr<SceneNode> live = NodeNamed("Pulser");
        ASSERT_TRUE(Write(Player(live), "clip.events[1].value", Num(7.0)));

        NodeFileLoader loader = MakeFileSystemNodeLoader(_fileSystem);
        pugi::xml_document saved;
        pugi::xml_node nodesEl = saved.append_child("nodes");
        String reason;
        ASSERT_TRUE(BuildNodeReference(*live, loader, nodesEl, reason)) << reason.c_str();
        EXPECT_EQ(XmlText(nodesEl).find("events["), String::npos) << XmlText(nodesEl).c_str();

        pugi::xml_document scene;
        ASSERT_TRUE(scene.load_string(SceneConfigText(XmlText(nodesEl.first_child())).c_str()));
        const IntrusivePtr<SceneManager> reloaded = LoadSceneManager(XmlNode{scene.document_element()}, loader);
        ASSERT_TRUE(reloaded);
        reloaded->Initialize();
        const IntrusivePtr<SceneNode> again = Require(reloaded->GetSceneByName("Main"_intern)).GetRootNode().GetChildren().front();
        EXPECT_EQ(ComponentTexts(*again), ComponentTexts(*live));
        const AnimationClip& clip = again->GetComponent<AnimationPlayerComponent>()->_clip;
        ASSERT_EQ(clip.events.size(), 2U);
        EXPECT_EQ(clip.events[1].value, 7.0f);
    }

    TEST_F(AnimationPlayerContentTest, ContentValidateFollowsNestedClipsAndNamesTheClipAndTheSubTrack) {
        WriteClipConfig("Ghost", R"(<tracks><track path="child/ghost/component/ClipProbe/speed" kind="Float"><keys><key time="0" value="0"/></keys></track></tracks>)");
        WriteClipConfig("Ramp", RampTracks(8));
        Write("config/ByName.xml", R"(<Clip><subTracks><subTrack clip="Ramp"/><subTrack clip="Ghost" start="1"/></subTracks></Clip>)");
        WriteNodeFile("Fine", ProbeAnd(PlayerElement("", R"(<clip><subTracks><subTrack clip="Ramp"/></subTracks></clip>)")));
        WriteNodeFile("Nested", ProbeAnd(PlayerElement("", R"(<clip><subTracks><subTrack clip="Ghost"/></subTracks></clip>)")));
        WriteNodeFile("Absent", ProbeAnd(PlayerElement("", R"(<clip><subTracks><subTrack clip="NoSuchClip"/></subTracks></clip>)")));
        WriteNodeFile("ByName", ProbeAnd(PlayerElement(R"(clipName="ByName")")));
        ASSERT_NO_FATAL_FAILURE(Start(Format("{}{}{}{}", Reference("Fine", "Fine"), Reference("Nested", "Nested"), Reference("Absent", "Absent"), Reference("ByName", "ByName"))));

        const ContentValidateAnswer answer = Validate();
        EXPECT_EQ(BriefsOf(answer), (Vector<String>{"Error Component Nested|AnimationPlayerComponent|clip", "Error Component Absent|AnimationPlayerComponent|clip",
                                                    "Error Component ByName|AnimationPlayerComponent|clipName"}));
        EXPECT_NE(MessageOf(answer, "Error Component Nested|AnimationPlayerComponent|clip").find("track 0 ('child/ghost/component/ClipProbe/speed') of clip 'Ghost': there is no child 'ghost'"),
                  String::npos);
        const String absent = MessageOf(answer, "Error Component Absent|AnimationPlayerComponent|clip");
        EXPECT_NE(absent.find("sub-track 0 ('NoSuchClip'): "), String::npos) << absent.c_str();
        EXPECT_NE(MessageOf(answer, "Error Component ByName|AnimationPlayerComponent|clipName").find("of clip 'Ghost'"), String::npos);
    }

    TEST_F(AnimationPlayerContentTest, AClipOfOnlyEventsOrSubTracksIsNeitherEmptyForTheComponentNorAWarning) {
        WriteNodeFile("Only", ProbeAnd(PlayerElement("", R"(<clip><events><event name="Hit" time="0.5"/></events></clip>)")));
        ASSERT_NO_FATAL_FAILURE(Start(R"(<node ref="nodes/Only"/>)"));
        EXPECT_TRUE(BriefsOf(Validate()).empty());
        EXPECT_TRUE(Player(NodeNamed("Only")).IsPlaying());
    }

    /// The component's own XML through the reflection writer and reader, with no scene
    class AnimationPlayerSerializationTest : public ::testing::Test {
    protected:
        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }
    };

    TEST_F(AnimationPlayerSerializationTest, AClipOfEveryTrackKindIsWrittenAndReadBackEqual) {
        const IntrusivePtr<AnimationPlayerComponent> player = New<AnimationPlayerComponent>();
        player->_speed = 2.0f;
        player->_playOnStart = false;
        player->_clip = ClipOf({FloatTrack("component/ClipProbe/speed", {Key(0.0f, 0.0f, EaseType::QuadOut), Key(1.0f, 8.0f)}),
                                Track("component/ClipProbe/visible", ClipTrackKind::Bool, {FlagKey(0.0f, false), FlagKey(0.5f, true)}),
                                Track("component/ClipProbe/tint", ClipTrackKind::Color, {TintKey(0.0f, Color{1, 2, 3, 4}), TintKey(1.0f, Color{5, 6, 7, 8})}),
                                Track("component/ClipProbe/offset", ClipTrackKind::Vec2, {OffsetKey(0.0f, 1.0f, 2.0f), OffsetKey(1.0f, 3.0f, 4.0f)})});
        player->_clip.repeat = 3;
        player->_clip.yoyo = true;

        XmlSerializer first;
        player->Serialize(first);
        const String text = XmlText(first.GetRootNode());
        for (const char* kind : {"Float", "Bool", "Color", "Vec2"}) {
            EXPECT_NE(text.find(Format("kind=\"{}\"", kind)), String::npos) << kind;
        }

        // The serializer writes the fields; a node file's element also names the type
        pugi::xml_document file;
        file.append_copy(first.GetRootNode()).prepend_attribute("type").set_value("AnimationPlayerComponent");
        const IntrusivePtr<IComponent> loaded = DeserializeComponent(file.document_element(), "round trip");
        ASSERT_TRUE(loaded);
        XmlSerializer second;
        loaded->Serialize(second);
        EXPECT_EQ(XmlText(second.GetRootNode()), text);

        const auto& read = *static_cast<const AnimationPlayerComponent*>(loaded.Get());
        ASSERT_EQ(read._clip.tracks.size(), 4U);
        EXPECT_EQ(read._clip.tracks[3].keys[1].valueY, 4.0f);
        EXPECT_EQ(read._clip.tracks[2].keys[1].color.r, 5);
        EXPECT_EQ(read._clip.tracks[2].keys[1].color.a, 8);
        EXPECT_EQ(read._clip.tracks[0].keys[0].ease, EaseType::QuadOut);
        EXPECT_EQ(read._clip.repeat, 3);
        EXPECT_FALSE(read._playOnStart);
    }

}  // namespace BECore::Tests
