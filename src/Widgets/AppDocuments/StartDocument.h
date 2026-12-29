#pragma once

#include <BECore/Control/JsonMemberMap.h>
#include <BECore/File/Path.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /// Name of the file in EditorLayoutDirectory() that holds the app document the person had open last
    inline constexpr StringView kStartDocumentFileName = "document.json";

    /**
     * @brief Opens an app document when the editor starts: the one that was open last, else the product's own (`EditorConfig::startDocument`)
     *
     * A product that names none starts on the scene, and nothing is remembered for it. A last document that no longer opens is a warning in the log and the
     * product's own is opened; when that fails too, a toast. A document that was never saved is not remembered, and closing one does not forget it.
     */
    class StartDocument {
    public:
        /// @p directory is EditorLayoutDirectory(), empty remembers nothing; @p first is `kind/name`
        StartDocument(Path directory, String first);

        /// Every frame of the editor: the first call of the run opens the document, unless one is open, the others remember what the person opened
        void Update();

    private:
        void Load();
        void Open();
        void Remember();

        Path _directory;
        String _first;
        String _last;  // kind/name, as the file has it
        JsonMemberMap _extra;
        bool _unread = false;  // the file could not be read when it was read last
    };

}  // namespace BECore
