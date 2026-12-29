#include "ExportUploadChoice.h"

#include <BECore/Control/ControlParams.h>
#include <BECore/Control/JsonView.h>

namespace BECore {

    namespace {

        constexpr StringView kUploadKey = "upload";

        void SetUpload(JsonMemberMap& members, bool upload) {
            members.SetWith(kUploadKey, [upload](JsonWriter& writer) { writer.Value(upload); });
        }

    }  // namespace

    bool ExportUploadChoice::Load(const Path& file) {
        _file = file;
        _stored = false;
        String text;
        JsonTape tape;
        if (_shared.Read(file, text, tape) == UserFileState::Text) {
            const JsonView root(tape, 0);
            _extra.Assign(root, {kUploadKey});
            _stored = GetParamBool(root, kUploadKey).value_or(false);
        }
        JsonMemberMap own;
        SetUpload(own, _stored);
        _shared.SetBase(own);
        return _stored;
    }

    void ExportUploadChoice::Write(bool upload) {
        // Noted before the write, so a folder that takes none is not tried every frame
        _stored = upload;
        JsonMemberMap content = _extra;
        SetUpload(content, upload);
        JsonMemberMap own;
        SetUpload(own, upload);
        if (const auto written = _shared.Write(_file, content, own, {}); !written) {
            LOG_WARNING("Export: the choice to upload is not kept: {}", written.error());
        }
    }

}  // namespace BECore
