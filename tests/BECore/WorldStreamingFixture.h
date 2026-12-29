#pragma once

#include <BECore/Config/ContentVersion.h>
#include <BECore/Control/ControlService.h>
#include <BECore/FileSystem/RemoteContent.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/Streaming/WorldStreamingComponent.h>
#include <BECore/ScriptSceneFixture.h>
#include <Common/GlbBuilder.h>
#include <Common/HeldWorkers.h>
#include <Common/TempPath.h>
#include <Common/Wait.h>
#include <EASTL/sort.h>
#include <TaskSystem/TaskManager.h>

namespace BECore::Tests {

    /// Little-endian, as the formats are
    inline void AppendNumber(Vector<uint8_t>& out, uint32_t value, int bytes) {
        for (int i = 0; i < bytes; ++i) {
            out.push_back(static_cast<uint8_t>(value >> (8 * i)));
        }
    }

    /// A mono 16-bit `.wav` of @p samples silent samples
    inline Vector<uint8_t> MakeSilence(uint32_t samples) {
        constexpr uint32_t kRate = 44100;
        constexpr uint32_t kSampleBytes = 2;
        const uint32_t dataBytes = samples * kSampleBytes;
        Vector<uint8_t> file;
        const auto tag = [&file](StringView name) { file.insert(file.end(), name.begin(), name.end()); };
        tag("RIFF");
        AppendNumber(file, 36 + dataBytes, 4);
        tag("WAVE");
        tag("fmt ");
        AppendNumber(file, 16, 4);
        AppendNumber(file, 1, 2);  // PCM
        AppendNumber(file, 1, 2);  // mono
        AppendNumber(file, kRate, 4);
        AppendNumber(file, kRate * kSampleBytes, 4);
        AppendNumber(file, kSampleBytes, 2);
        AppendNumber(file, kSampleBytes * 8, 2);
        tag("data");
        AppendNumber(file, dataBytes, 4);
        file.insert(file.end(), dataBytes, uint8_t{0});
        return file;
    }

    /// A `.r16` of @p side x @p side samples, all at @p share of the way from the lowest height to the highest
    inline Vector<uint8_t> MakeFlatHeightMap(uint32_t side, float share) {
        const auto raw = static_cast<uint32_t>(share * 65535.0f + 0.5f);
        Vector<uint8_t> file;
        for (size_t i = 0; i < size_t{side} * side; ++i) {
            AppendNumber(file, raw, 2);
        }
        return file;
    }

    /// The smallest model a renderer and a hull take
    inline Vector<uint8_t> MakeTetrahedronGlb() {
        GlbBuilder builder;
        const uint32_t corners = builder.Accessor<float>("VEC3", {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f});
        const uint32_t indices = builder.Accessor<uint16_t>("SCALAR", {0, 1, 2, 0, 3, 1, 0, 2, 3, 1, 3, 2});
        return builder.Build(Format(R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{}}},"indices":{}}}]}}],"nodes":[{{"mesh":0}}])", corners, indices));
    }

    inline void WriteBytes(const Path& path, const Vector<uint8_t>& bytes) {
        WriteFile(path, StringView(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    }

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
#if !BE_SINGLE_THREAD
            {
                // A read on the pool walks the mount layers without a lock (Scene/Streaming/CLAUDE.md, "Threads"). With every worker held no read
                // runs, and one still queued finds its request dropped
                HeldWorkers held(*TaskManager::GetInstance().GetThreadPool(), true);
                EXPECT_TRUE(held.AllHeld());
            }
#endif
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
            CoreManager::GetRemoteContent().Update(CoreManager::GetResourceManager().GetPendingCount() == 0);
#if BE_SINGLE_THREAD
            // The reads go on only in a frame of the tasks here; TaskManager::Update takes a PassKey
            TaskScheduler& scheduler = Require(TaskManager::GetInstance().GetScheduler());
            scheduler.ProcessMainThreadTasks();
            scheduler.ProcessBackgroundSlices(TaskManager::GetInstance().GetFrameBudget());
#endif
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

        /// The names of the pieces in the scene, sorted: the order of going in is not promised
        String Pieces() {
            Vector<String> names;
            for (const auto& child : Node("World").GetChildren()) {
                names.push_back(child->GetName().CStr());
            }
            return SortedList(eastl::move(names));
        }

        static String SortedList(Vector<String> items) {
            eastl::sort(items.begin(), items.end());
            String text;
            for (const String& item : items) {
                text += text.empty() ? "" : ", ";
                text += item;
            }
            return text;
        }

        float XOf(StringView piece) {
            return Require(Node(piece).FindTransform()).GetPosition().x;
        }

        uint64_t _loadsInScene = 0;  // loads the scene updates made, which held the main thread

    private:
        Vector<Path> _configLayers;
    };

}  // namespace BECore::Tests
