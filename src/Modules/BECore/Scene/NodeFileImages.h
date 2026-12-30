#pragma once

#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <pugixml.hpp>

namespace BECore {

    class FileSystem;

    /**
     * @brief Per node file the `<node>` that the authored instances of the loaded scenes were made from. Main thread only
     *
     * Whatever makes or compares such an instance reads through Load(): a file that changed on disk then counts for none of them until the scenes took it
     * (`Edit/CLAUDE.md`, "A changed node file"), so a save in between writes no old value as an override. What validates, cooks or edits files reads the disk.
     */
    class NodeFileImages {
    public:
        /// A `<node>` that is to be the image of a node file
        struct Change {
            String ref;
            UniquePtr<pugi::xml_document> document;
        };

        /// @p fileSystem outlives the images
        explicit NodeFileImages(const FileSystem& fileSystem);

        [[nodiscard]] const FileSystem& GetFileSystem() const {
            return _fileSystem;
        }

        /// What a NodeFileLoader does (SceneNodeFiles.h): answers the image of @p ref, else reads the file as MakeFileSystemNodeLoader does and keeps what loaded.
        /// A load that fails keeps nothing, so the next one reads the disk again
        [[nodiscard]] bool Load(StringView ref, pugi::xml_document& out, String& error);

        /// Load() as a loader; the images outlive it
        [[nodiscard]] NodeFileLoader MakeLoader();

        /**
         * @brief Reads every file that has an image again and appends to @p out those that load as another node than it, each with what it loads as now. The images stay as they are
         *
         * A file that no longer loads counts as unchanged and keeps its image, with one warning until it loads again.
         */
        void CollectChanges(Vector<Change>& out);

        /// Each `<node>` of @p changes becomes the image of its file
        void Take(Vector<Change>&& changes);

        [[nodiscard]] bool Holds(StringView ref) const {
            return _images.find(ref) != _images.end();
        }

        /// The image of @p ref, which Take() puts back after it moved; none without one
        [[nodiscard]] Optional<Change> CopyImage(StringView ref) const;

        /// Moves with every change of the images: what was made from them is then to be made again
        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

    private:
        struct Image {
            UniquePtr<pugi::xml_document> document;
            bool unreadable = false;  // the file did not load at the last look, which was said
        };

        const FileSystem& _fileSystem;
        NodeFileLoader _files;
        HashMap<String, Image> _images;
        uint64_t _version = 0;
    };

    /// NodeFileImages::Load() of the images of CoreManager: the loader over them for a NodeFileLoaderRef
    [[nodiscard]] bool LoadFromNodeFileImages(StringView ref, pugi::xml_document& out, String& error);

}  // namespace BECore
