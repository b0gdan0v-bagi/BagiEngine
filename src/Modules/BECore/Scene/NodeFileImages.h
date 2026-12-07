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
        /// A node file whose `<node>` on disk is another one than its image
        struct Change {
            String ref;
            UniquePtr<pugi::xml_document> document;  ///< what the file loads as now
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
         * @brief Reads every file that has an image again and appends to @p out those that load as another node. The images stay as they are
         *
         * A file that no longer loads counts as unchanged and keeps its image, with one warning until it loads again.
         */
        void CollectChanges(Vector<Change>& out);

        /// What CollectChanges() read becomes the images
        void Take(Vector<Change>&& changes);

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

}  // namespace BECore
