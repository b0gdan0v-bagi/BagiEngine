#pragma once

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>

namespace BECore::Tests {

    /// A running scene with a world of pieces. Node files are found in the config layers of the engine's file system, so the pieces of a test are files
    /// of a layer mounted over them
    class WorldStreamingFixture : public ScriptSceneTest {
    protected:
        /// A spacing of the places far above the load distance, so that the focus has one piece at a time
        static constexpr double kApart = 100.0;

        WorldStreamingFixture() : ScriptSceneTest("world_streaming") {}

        void SetUp() override {
            ScriptSceneTest::SetUp();
            MakeEmptyDirectory(_dir / "nodes");
            const auto layers = CoreManager::GetFileSystem().GetMountLayers("config"_intern);
            _configLayers.assign(layers.begin(), layers.end());
            ASSERT_TRUE(CoreManager::GetFileSystem().Mount("config"_intern, _dir));
            WritePiece("world_cell", R"(<component type="TransformComponent" x="7" scaleX="2"/>)");
            WritePiece("world_bare", "");
            WriteFile(_dir / "nodes/world_broken.xml", "<node name=");
        }

        void TearDown() override {
            CoreManager::GetControlService().SetManualClock(false);
            _manager.Reset();
            // A mount point goes with all its layers: those of the engine come back
            CoreManager::GetFileSystem().Unmount("config"_intern);
            for (const Path& layer : _configLayers) {
                CoreManager::GetFileSystem().Mount("config"_intern, layer);
            }
            ScriptSceneTest::TearDown();
        }

        void WritePiece(StringView name, StringView components) const {
            WriteFile(_dir / Format("nodes/{}.xml", name), Format(R"(<node contentVersion="{}" name="Cell"><components>{}</components></node>)", kContentVersion, components));
        }

        /// A frame as the app runs it: what was loaded in the background is delivered before the scene updates
        void Frame() {
            CoreManager::GetResourceManager().Update();
            const uint64_t loads = CountLoads();
            ScriptSceneTest::Frame();
            _loadsInScene += CountLoads() - loads;
        }

        static uint64_t CountLoads() {
            return CoreManager::GetResourceManager().GetLoadStats().GetTotals().loads;
        }

        /// A scene with the focus at @p focusX and a world that follows it, with the attributes @p fields; @p more stands beside them
        void LoadWorld(float focusX = 0.0f, StringView more = {}, StringView fields = {}) {
            Load(Format(R"(<node name="Focus" refId="Focus"><components><component type="TransformComponent" x="{}"/></components></node>)"
                        R"(<node name="World"><components><component type="WorldStreamingComponent" focus="Focus" loadDistance="10" unloadMargin="5" {}/></components></node>{})",
                        focusX, fields, more));
        }

        /// A piece of the node file @p ref at @p x along the first axis
        void Add(double x, StringView ref = "nodes/world_cell", float radius = 2.0f) {
            World().AddPiece(PoolString::Intern(ref), Vec3d{x, 0.0, 0.0}, radius);
        }

        WorldStreamingComponent& World() {
            return Require(Node("World").GetComponent<WorldStreamingComponent>());
        }

        void MoveFocus(float x) {
            Require(Node("Focus").FindTransform()).SetPosition({x, 0.0f, 0.0f});
        }

        /// Frames until nothing is pending: the reads are the task system's
        void Settle() {
            if (HasFailure()) {
                return;
            }
            Frame();
            EXPECT_TRUE(WaitUntil([&] {
                Frame();
                return World().IsSettled();
            }));
        }

        /// The names of the pieces in the scene, in tree order
        String Pieces() {
            String names;
            for (const auto& child : Node("World").GetChildren()) {
                names += names.empty() ? "" : ", ";
                names += child->GetName().CStr();
            }
            return names;
        }

        float XOf(StringView piece) {
            return Require(Node(piece).FindTransform()).GetPosition().x;
        }

        uint64_t _loadsInScene = 0;  // loads the scene updates made, which held the main thread

    private:
        Vector<Path> _configLayers;
    };

}  // namespace BECore::Tests
