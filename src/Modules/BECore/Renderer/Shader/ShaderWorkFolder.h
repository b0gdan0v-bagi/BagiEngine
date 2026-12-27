#pragma once

#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// The temp folder of the OS from its environment (the file layer knows none), empty when there is none
    [[nodiscard]] Path SystemTempFolder();

    /// A folder `work-<unique>` for the tools of one compile, removed with the object. The process never destroys its library, so a folder
    /// owned by the library would be left behind by every run; a compile owns one and gives it up when it is done
    class ShaderWorkFolder {
    public:
        /// No folder
        ShaderWorkFolder() = default;

        /// Makes the folder in @p parent, or in the system temp folder when @p parent is empty or unusable, so a compile without a cache still
        /// has a place to work
        explicit ShaderWorkFolder(const Path& parent);

        ~ShaderWorkFolder();
        ShaderWorkFolder(ShaderWorkFolder&& other) noexcept;
        ShaderWorkFolder& operator=(ShaderWorkFolder&& other) noexcept;
        ShaderWorkFolder(const ShaderWorkFolder&) = delete;
        ShaderWorkFolder& operator=(const ShaderWorkFolder&) = delete;

        /// Empty when there is no folder or none could be made
        [[nodiscard]] const String& Folder() const {
            return _folder;
        }

    private:
        void Make(const Path& parent);
        void Remove();

        String _folder;
    };

}  // namespace BECore
