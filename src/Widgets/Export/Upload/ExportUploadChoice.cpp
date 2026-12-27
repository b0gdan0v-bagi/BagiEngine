#include "ExportUploadChoice.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonView.h>
#include <Widgets/EditorLayout/EditorUserFile.h>

namespace BECore {

    namespace {

        constexpr StringView kUploadKey = "upload";

    }  // namespace

    bool ExportUploadChoice::Load(const Path& file) {
        _file = file;
        _stored = false;
        String text;
        JsonTape tape;
        if (ReadEditorJsonFile(file, text, tape, _unreadable)) {
            const JsonView root(tape, 0);
            _extra.Assign(root, {kUploadKey});
            _stored = GetParamBool(root, kUploadKey).value_or(false);
        }
        return _stored;
    }

    void ExportUploadChoice::Write(bool upload) {
        // Noted before the write, so a folder that takes none is not tried every frame
        _stored = upload;
        JsonMemberMap content = _extra;
        content.SetWith(kUploadKey, [upload](JsonWriter& writer) { writer.Value(upload); });
        if (const auto written = WriteEditorJsonFile(_file, content, _unreadable); !written) {
            LOG_WARNING("Export: the choice to upload is not kept: {}", written.error());
        }
    }

}  // namespace BECore
