#pragma once

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /**
     * Makes an existing folder part of the content while the object lives, under a mount point of its own. The loaders of content take an
     * absolute path only from inside the content, so a test that hands them one mounts its temporary folder. The core services must be up.
     */
    class ScopedContentMount {
    public:
        explicit ScopedContentMount(const Path& folder) : _name(NextName()) {
            EXPECT_TRUE(CoreManager::GetFileSystem().Mount(_name, folder)) << folder.CStr();
        }
        ~ScopedContentMount() {
            CoreManager::GetFileSystem().Unmount(_name);
        }
        ScopedContentMount(const ScopedContentMount&) = delete;
        ScopedContentMount& operator=(const ScopedContentMount&) = delete;

        /// The path of @p fileName of the folder as the FileSystem sees it
        [[nodiscard]] String VirtualPath(StringView fileName) const {
            return Format("{}/{}", _name.ToStringView(), fileName);
        }

    private:
        static PoolString NextName() {
            static int count = 0;
            return PoolString::Intern(StringView(Format("scoped-content-{}", ++count)));
        }

        PoolString _name;
    };

    /**
     * Adds an existing folder as a layer of the engine's `assets` mount while the object lives, so the resource loaders find what it holds under
     * `assets/`; the layers of before come back on destruction. The core services must be up.
     */
    class ScopedAssetsLayer {
    public:
        explicit ScopedAssetsLayer(const Path& folder) : _previous(CoreManager::GetFileSystem().GetMountLayers(MountPoints::assets)) {
            _mounted = CoreManager::GetFileSystem().Mount(MountPoints::assets, folder);
        }
        ~ScopedAssetsLayer() {
            FileSystem& engine = CoreManager::GetFileSystem();
            engine.Unmount(MountPoints::assets);
            for (const Path& layer : _previous) {
                engine.Mount(MountPoints::assets, layer);
            }
        }
        ScopedAssetsLayer(const ScopedAssetsLayer&) = delete;
        ScopedAssetsLayer& operator=(const ScopedAssetsLayer&) = delete;

        [[nodiscard]] bool IsMounted() const {
            return _mounted;
        }

    private:
        Vector<Path> _previous;
        bool _mounted = false;
    };

}  // namespace BECore::Tests
