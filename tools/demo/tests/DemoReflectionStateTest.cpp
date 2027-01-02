// The reflected state of the shipped demo scene: its hash as the proof that a replay repeats, and the changed-only write and the patch over its components

#include <BECore/Control/ControlService.h>
#include <BECore/Reflection/BinaryDeserializer.h>
#include <BECore/Reflection/BinarySerializer.h>
#include <BECore/Reflection/Diff/ChangedFields.h>
#include <BECore/Reflection/Diff/ReflectedCompare.h>
#include <BECore/Reflection/Diff/ReflectedPatch.h>
#include <Demo/DemoGame.h>
#include <Events/InputEvents.h>
#include <tests/DemoSceneFixture.h>

namespace BECore::Demo::Tests {

    namespace {

        constexpr const char* kBurst = "Burst";
        constexpr const char* kAnimate = "Animate";
        constexpr const char* kEmission = "Emission";
        constexpr StringView kComponentKey = "component";
        constexpr int kStepFrames = 8;
        constexpr int kShowcaseFrames = 24;
        /// The scenes whose components are held to the changed-fields write and the patch: the first scene of the file and the catalog
        const PoolString kShippedScenes[] = {DemoShowcaseNames::scene, DemoNames::scene};

        /// One step of a replay: a click on an element of the panel, @p at of its width from the left (no click without an element), and the frames after it
        struct Step {
            const char* element = nullptr;
            float at = 0.5f;
            int frames = kStepFrames;
        };

        /// The tweens run in the last step, so a frame there moves nodes; it has no input of its own, so a case may give it one
        Vector<Step> Script() {
            return {{}, {kBurst}, {kEmission, 0.75f}, {kAnimate}, {kAnimate}, {}};
        }

        template <typename Visit>
        void ForEachComponent(const SceneNode& node, const Visit& visit) {
            for (const auto& component : node.GetComponents()) {
                visit(node, *component);
            }
            for (const auto& child : node.GetChildren()) {
                ForEachComponent(*child, visit);
            }
        }

        template <typename Write>
        Vector<uint8_t> BinaryOf(const Write& write) {
            BinarySerializer serializer;
            serializer.BeginObject(kComponentKey);
            write(serializer);
            serializer.EndObject();
            return serializer.GetData();
        }

        /// Loads what BinaryOf wrote into @p target, which stays as it was made where the data says nothing
        void LoadBinary(const Vector<uint8_t>& data, const TypedRef& target) {
            BinaryDeserializer deserializer;
            ASSERT_TRUE(deserializer.LoadFromBuffer(data));
            ASSERT_TRUE(deserializer.BeginObject(kComponentKey));
            target.type->deserialize(target.object, deserializer);
            deserializer.EndObject();
            EXPECT_FALSE(deserializer.HasErrors()) << deserializer.GetErrors().front().errorMessage.c_str();
        }

    }  // namespace

    class DemoReflectionStateTest : public DemoSceneFixture {
    protected:
        void TearDown() override {
            DemoSceneFixture::TearDown();
            CoreManager::GetControlService().SetManualClock(false);
        }

        void ShowScene(PoolString scene) {
            BECore::Tests::Require(AppManager::GetInstance().GetActive()->Cast<DemoGame>()).SwitchScene(scene);
            ASSERT_EQ(GetScene().GetName(), scene);
        }

        /// The hash of the scene after every frame of @p script, played on a fresh load. Use through ASSERT_NO_FATAL_FAILURE
        void Replay(const Vector<Step>& script, Vector<uint64_t>& hashes) {
            if (_manager) {
                DemoSceneFixture::TearDown();
            }
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            for (const Step& step : script) {
                if (step.element != nullptr) {
                    ASSERT_NO_FATAL_FAILURE(Click(step.element, step.at));
                }
                for (int i = 0; i < step.frames; ++i) {
                    Update();
                    hashes.push_back(ReflectedHash(GetScene()));
                }
            }
        }
    };

    TEST_F(DemoReflectionStateTest, AReplayWithTheSameInputsRepeatsTheStateHashes) {
        Vector<uint64_t> first;
        ASSERT_NO_FATAL_FAILURE(Replay(Script(), first));
        Vector<uint64_t> second;
        ASSERT_NO_FATAL_FAILURE(Replay(Script(), second));
        EXPECT_EQ(first, second);

        Vector<Step> shorter = Script();
        --shorter.back().frames;
        Vector<uint64_t> oneFrameLess;
        ASSERT_NO_FATAL_FAILURE(Replay(shorter, oneFrameLess));
        EXPECT_NE(BECore::Tests::Back(oneFrameLess), BECore::Tests::Back(first));

        Vector<Step> busier = Script();
        busier.back().element = kEmission;
        busier.back().at = 1.0f;
        Vector<uint64_t> oneInputMore;
        ASSERT_NO_FATAL_FAILURE(Replay(busier, oneInputMore));
        EXPECT_NE(BECore::Tests::Back(oneInputMore), BECore::Tests::Back(first));
    }

    /// Each stress scene is shown, its count is asked for through the slider's action and the frames after it are hashed: the second play repeats the first
    TEST_F(DemoReflectionStateTest, AReplayOfTheStressScenesRepeatsTheStateHashes) {
        // As a replay runs: on the real clock the world of `StressRide` takes the read of its tile whenever the pool has it
        CoreManager::GetControlService().SetManualClock(true);
        const auto play = [this](Vector<uint64_t>& hashes) {
            if (_manager) {
                DemoSceneFixture::TearDown();
            }
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            _renderer->width = kStressViewWidth;
            _renderer->height = kStressViewHeight;
            GiveDevice();
            for (const DemoStressScene& row : DemoStressNames::scenes) {
                if (!IsOffered(row)) {
                    continue;
                }
                InputEvents::ActionEvent::Emit(DemoSwitcherNames::action, PoolString::Intern(row.scene));
                for (int i = 0; i < kStepFrames; ++i) {
                    Update();
                    hashes.push_back(ReflectedHash(GetScene()));
                }
                if (row.counted) {
                    InputEvents::ActionEvent::Emit(DemoStressNames::countAction, PoolString::Intern(Format("{}", row.count / 2)));
                }
                for (int i = 0; i < kStepFrames; ++i) {
                    Update();
                    hashes.push_back(ReflectedHash(GetScene()));
                }
            }
        };
        Vector<uint64_t> first;
        ASSERT_NO_FATAL_FAILURE(play(first));
        Vector<uint64_t> second;
        ASSERT_NO_FATAL_FAILURE(play(second));
        EXPECT_EQ(first, second);
    }

    /// The camera's orbit, the crystal's spin and the lantern's flicker run in it: the second play repeats the first, and a frame changes the hash
    TEST_F(DemoReflectionStateTest, AReplayOfTheShowcaseRepeatsTheStateHashes) {
        const auto play = [this](Vector<uint64_t>& hashes) {
            if (_manager) {
                DemoSceneFixture::TearDown();
            }
            ASSERT_NO_FATAL_FAILURE(LoadScene());
            InputEvents::ActionEvent::Emit(DemoSwitcherNames::action, DemoShowcaseNames::scene);
            for (int i = 0; i < kShowcaseFrames; ++i) {
                Update();
                hashes.push_back(ReflectedHash(GetScene()));
            }
            ASSERT_EQ(GetScene().GetName(), DemoShowcaseNames::scene);
        };
        Vector<uint64_t> first;
        ASSERT_NO_FATAL_FAILURE(play(first));
        Vector<uint64_t> second;
        ASSERT_NO_FATAL_FAILURE(play(second));
        EXPECT_EQ(first, second);
        EXPECT_NE(first.front(), first.back()) << "nothing of the scene moves";
    }

    TEST_F(DemoReflectionStateTest, EveryShippedComponentLoadsBackFromItsChangedFieldsAlone) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        size_t components = 0;
        size_t fullBytes = 0;
        size_t changedBytes = 0;
        for (const PoolString scene : kShippedScenes) {
            ASSERT_NO_FATAL_FAILURE(ShowScene(scene));
            ForEachComponent(GetScene().GetRootNode(), [&](const SceneNode& node, const IComponent& component) {
                const TypedRef shipped = TypedRef::Of(component);
                ASSERT_TRUE(shipped && shipped.type->create != nullptr) << node.GetName().CStr();
                SCOPED_TRACE(Format("{} of {}", shipped.type->Name(), node.GetName().CStr()).c_str());

                const Vector<uint8_t> full = BinaryOf([&](ISerializer& serializer) { component.Serialize(serializer); });
                const Vector<uint8_t> changed = BinaryOf([&](ISerializer& serializer) { SaveNonDefaultFields(serializer, component); });
                const OwnedObject fromFull = shipped.type->create();
                const OwnedObject fromChanged = shipped.type->create();
                const TypedRef fullRef{fromFull.Get(), shipped.type, false};
                const TypedRef changedRef{fromChanged.Get(), shipped.type, false};
                ASSERT_NO_FATAL_FAILURE(LoadBinary(full, fullRef));
                ASSERT_NO_FATAL_FAILURE(LoadBinary(changed, changedRef));
                EXPECT_TRUE(ReflectedEquals(shipped, fullRef)) << "the full write does not round-trip";
                EXPECT_TRUE(ReflectedEquals(fullRef, changedRef));

                ++components;
                fullBytes += full.size();
                changedBytes += changed.size();
            });
        }
        EXPECT_GT(components, 0u);
        EXPECT_LT(changedBytes, fullBytes) << Format("{} components: {} bytes of changed fields, {} bytes in full", components, changedBytes, fullBytes).c_str();
    }

    TEST_F(DemoReflectionStateTest, ThePatchFromADefaultComponentRebuildsEveryShippedOne) {
        ASSERT_NO_FATAL_FAILURE(LoadScene());
        for (const PoolString scene : kShippedScenes) {
            ASSERT_NO_FATAL_FAILURE(ShowScene(scene));
            ForEachComponent(GetScene().GetRootNode(), [](const SceneNode& node, const IComponent& component) {
                const TypedRef shipped = TypedRef::Of(component);
                ASSERT_TRUE(shipped && shipped.type->create != nullptr) << node.GetName().CStr();
                SCOPED_TRACE(Format("{} of {}", shipped.type->Name(), node.GetName().CStr()).c_str());

                const OwnedObject untouched = shipped.type->create();
                const auto patch = ReflectedDiff(TypedRef{untouched.Get(), shipped.type, false}, shipped);
                ASSERT_TRUE(patch.has_value()) << patch.error().message.c_str();
                const OwnedObject rebuilt = shipped.type->create();
                const TypedRef rebuiltRef{rebuilt.Get(), shipped.type, false};
                const auto applied = ApplyPatch(rebuiltRef, *patch);
                ASSERT_TRUE(applied.has_value()) << "op " << applied.error().op << ": " << applied.error().message.c_str();
                EXPECT_TRUE(ReflectedEquals(shipped, rebuiltRef));
            });
        }
    }

}  // namespace BECore::Demo::Tests
