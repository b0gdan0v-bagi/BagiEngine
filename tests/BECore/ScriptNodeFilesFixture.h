#pragma once

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Memory/FrameArena.h>
#include <BECore/ScriptSceneFixture.h>

namespace BECore::Tests {

    /// A ScriptSceneTest whose scripts can `self:spawn`: the node files of the case are mounted over the engine's configs
    class ScriptNodeFilesTest : public ScriptSceneTest {
    protected:
        explicit ScriptNodeFilesTest(const char* mountPoint) : ScriptSceneTest(mountPoint) {}

        void SetUp() override {
            ScriptSceneTest::SetUp();
            FileSystem& files = CoreManager::GetFileSystem();
            _engineLayers = files.GetMountLayers(MountPoints::config);
            MakeDirectory(_dir / "config");
            MakeDirectory(_dir / "config" / "nodes");
            ASSERT_TRUE(files.Mount(MountPoints::config, _dir / "config"));
            FrameArena::Advance();
        }

        // FileSystem has no call to take one layer out: the mount point goes and the engine's layers come back in their order
        void TearDown() override {
            _manager.Reset();
            FileSystem& files = CoreManager::GetFileSystem();
            files.Unmount(MountPoints::config);
            for (const Path& layer : _engineLayers) {
                EXPECT_TRUE(files.Mount(MountPoints::config, layer));
            }
            ScriptSceneTest::TearDown();
        }

        /// The node file `nodes/<name>`: a node called @p name with the elements @p body
        void WriteNodeFile(const char* name, StringView body) {
            WriteFile(_dir / "config" / "nodes" / Format("{}.xml", name).c_str(), Format(R"(<node contentVersion="{}" name="{}">{}</node>)", kContentVersion, name, body));
        }

    private:
        Vector<Path> _engineLayers;
    };

}  // namespace BECore::Tests
