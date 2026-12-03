#include <BECore/Profiler/Backends/ChromeTraceJson.h>

namespace BECore {

    std::expected<TraceFileWriter, String> TraceFileWriter::Open(StringView path) {
        auto file = File::Open(path, FileMode::Write);
        if (!file) {
            return std::unexpected(Format("cannot write '{}': {}", path, file.error()));
        }
        return TraceFileWriter(std::move(*file), String(path.data(), path.size()));
    }

    TraceFileWriter::TraceFileWriter(File file, String fileName) : _file(std::move(file)), _fileName(std::move(fileName)) {}

    void TraceFileWriter::Write(const String& text) {
        if (_file.IsOpen() && !_failed && !_file.Write(text)) {
            _failed = true;
        }
    }

    std::expected<void, String> TraceFileWriter::Close() {
        const bool closed = _file.IsOpen() && _file.Close().has_value();
        if (_failed || !closed) {
            return std::unexpected(Format("cannot write '{}': the disk refused part of it", _fileName));
        }
        return {};
    }

    std::expected<void, String> WriteTextFile(StringView path, const String& text) {
        auto file = TraceFileWriter::Open(path);
        if (!file) {
            return std::unexpected(std::move(file.error()));
        }
        file->Write(text);
        return file->Close();
    }

}  // namespace BECore
