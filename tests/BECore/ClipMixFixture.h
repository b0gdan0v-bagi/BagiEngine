#pragma once

// The fixture of the tests of ClipMixer: a scene with one node that carries a `ClipProbe`, a manager driven by hand, a mixer.

#include <BECore/Animation/TweenManager.h>
#include <BECore/ClipTestHelpers.h>
#include <BECore/ClipTestTypes.h>
#include <BECore/Clips/ClipMixer.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <Common/EngineEnvironment.h>
#include <Common/Require.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    using ClipTest::ClipProbe;

    class ClipMixFixture : public ::testing::Test {
    protected:
        // Frame times, key times and weights are powers of two, so the sums and the blends are exact
        static constexpr float kFrame = 0.25f;

        static void SetUpTestSuite() {
            EngineEnvironment::EnsureCoreServices();
        }

        void SetUp() override {
            XmlDeserializer reader;
            ASSERT_TRUE(reader.LoadFromString(R"(<SceneManager><scenes><scene type="Scene" name="Main"/></scenes></SceneManager>)"));
            _manager = New<SceneManager>();
            _manager->Deserialize(reader);
            ASSERT_FALSE(reader.HasErrors());
            _manager->Initialize();
            _root = Require(_manager->GetSceneByName("Main"_intern)).CreateNode("Root"_intern);
            _node = ProbeNode("A");
        }

        void TearDown() override {
            _mixer->Clear();
            _node.Reset();
            _root.Reset();
            _manager.Reset();
        }

        IntrusivePtr<SceneNode> ProbeNode(StringView name) {
            IntrusivePtr<SceneNode> node = Require(_manager->GetSceneByName("Main"_intern)).CreateNode(PoolString::Intern(name), _root.Get());
            node->AddComponent(New<ClipProbe>());
            return node;
        }

        static ClipProbe& Probe(const IntrusivePtr<SceneNode>& node) {
            return Require(node->GetComponent<ClipProbe>());
        }

        ClipProbe& Probe() {
            return Probe(_node);
        }

        /// @p clip as a layer of the mixer on the fixture's node
        IntrusivePtr<ClipLayer> Start(const AnimationClip& clip, float weight, ClipPlayOptions options = {}) {
            return _mixer->Play(_tweens, *_node, clip, std::move(options), weight);
        }

        void Frames(int count) {
            for (int frame = 0; frame < count; ++frame) {
                _tweens.Advance(kFrame);
            }
        }

        /// A float track of @p path that goes from @p from to @p to in @p seconds
        static AnimationClip Ramp(StringView path, float from, float to, float seconds = 1.0f) {
            return ClipOf({FloatTrack(path, {Key(0.0f, from), Key(seconds, to)})});
        }

        static AnimationClip Speed(float from, float to, float seconds = 1.0f) {
            return Ramp("component/ClipProbe/speed", from, to, seconds);
        }

        TweenManager _tweens;
        IntrusivePtr<ClipMixer> _mixer = New<ClipMixer>();
        IntrusivePtr<SceneManager> _manager;
        IntrusivePtr<SceneNode> _root;
        IntrusivePtr<SceneNode> _node;
    };

}  // namespace BECore::Tests
