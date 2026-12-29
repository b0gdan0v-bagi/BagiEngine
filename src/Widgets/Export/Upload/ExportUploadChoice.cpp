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

    bool ExportUploadChoice::Load(const Path& file, UserFileRetry::Clock::time_point now) {
        _file = file;
        _stored = false;
        _extra.Clear();
        _retry.Succeed();
        _unread = Read() == UserFileState::Unreadable;
        _tried = _stored;
        _shared.SetBase(BuildOwn(_stored));
        if (_unread) {
            _retry.Fail(PathFilename(_file.View()), now);
        }
        return _stored;
    }

    bool ExportUploadChoice::Store(bool upload, UserFileRetry::Clock::time_point now) {
        if (_file.Empty()) {
            return upload;
        }
        if (_retry.IsPending()) {
            if (upload != _tried || _retry.IsDue(now)) {
                upload = Retry(upload, now);
            }
        } else if (upload != _stored) {
            Write(upload, now);
        }
        _retry.Update();
        return upload;
    }

    void ExportUploadChoice::Flush(bool upload) {
        if (_retry.IsPending() && upload != _stored && !Write(upload, UserFileRetry::Clock::now())) {
            LOG_WARNING("Export: the choice to upload is lost");
        }
    }

    UserFileState ExportUploadChoice::Read() {
        String text;
        JsonTape tape;
        const UserFileState state = _shared.Read(_file, text, tape);
        if (state == UserFileState::Text) {
            const JsonView root(tape, 0);
            _extra.Assign(root, {kUploadKey});
            _stored = GetParamBool(root, kUploadKey).value_or(false);
        }
        return state;
    }

    bool ExportUploadChoice::Write(bool upload, UserFileRetry::Clock::time_point now, uint32_t lockWaitMs) {
        _tried = upload;
        JsonMemberMap content = _extra;
        SetUpload(content, upload);
        if (const auto written = _shared.Write(_file, content, BuildOwn(upload), {}, nullptr, lockWaitMs); !written) {
            if (!_retry.IsPending()) {
                LOG_WARNING("Export: the choice to upload is not kept: {}", written.error());
            }
            _retry.Fail(PathFilename(_file.View()), now);
            return false;
        }
        _stored = upload;
        if (!_unread) {
            _retry.Succeed();
        }
        return true;
    }

    bool ExportUploadChoice::Retry(bool upload, UserFileRetry::Clock::time_point now) {
        _tried = upload;
        // Asked first: a read or a write of a held file would log at every try
        if (ReadUserFile(_file).state == UserFileState::Unreadable) {
            _retry.Fail(PathFilename(_file.View()), now);
            return upload;
        }
        if (upload != _stored && !Write(upload, now, kEditorFileLockRetryWaitMs)) {
            return upload;
        }
        if (_unread) {
            const UserFileState state = Read();
            if (state == UserFileState::Unreadable) {
                _retry.Fail(PathFilename(_file.View()), now);
                return upload;
            }
            _unread = false;
            if (state == UserFileState::Text) {
                upload = _stored;
                _tried = upload;
            }
            _shared.SetBase(BuildOwn(_stored));
        }
        _retry.Succeed();
        return upload;
    }

    JsonMemberMap ExportUploadChoice::BuildOwn(bool upload) {
        JsonMemberMap own;
        SetUpload(own, upload);
        return own;
    }

}  // namespace BECore
