#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <Widgets/EditorLayout/EditorUserFile.h>

namespace BECore {

    /// The "Upload to builds" tick of the Export window, kept in a per-user file of the editor whose other keys it writes back, those another editor
    /// added since the read included (`EditorSharedFile`)
    class ExportUploadChoice {
    public:
        /// Takes the file @p file and what it holds: off without one, and off with a warning for one that cannot be read
        [[nodiscard]] bool Load(const Path& file);

        /// Writes @p upload when the file does not hold it; a write that fails is a warning. Nothing before `Load`
        void Store(bool upload) {
            if (upload != _stored && !_file.Empty()) {
                Write(upload);
            }
        }

    private:
        void Write(bool upload);

        Path _file;
        EditorSharedFile _shared;
        JsonMemberMap _extra;
        bool _stored = false;
    };

}  // namespace BECore
