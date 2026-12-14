#include "ShadersPanelModel.h"

#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/Shader/ShaderDiagnostics.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>
#include <EASTL/algorithm.h>
#include <Generated/ShadersPanelModel.gen.hpp>
#include <Widgets/Console/EditorLauncher.h>

namespace BECore {

    namespace {

        constexpr size_t kMessageLineBytes = 64;
        constexpr unsigned char kContinuationMask = 0xC0;
        constexpr unsigned char kContinuation = 0x80;

        /// Lines of at most `kMessageLineBytes`, broken at a blank where there is one: one long line would squeeze the other columns of the table
        String WrapMessage(StringView text) {
            String wrapped;
            while (text.size() > kMessageLineBytes) {
                const size_t newline = text.substr(0, kMessageLineBytes + 1).find('\n');
                size_t cut = newline != StringView::npos ? newline : text.rfind(' ', kMessageLineBytes);
                size_t skipped = 1;
                if (cut == StringView::npos || cut == 0) {
                    cut = kMessageLineBytes;
                    skipped = 0;
                    while (cut > 1 && (static_cast<unsigned char>(text[cut]) & kContinuationMask) == kContinuation) {
                        --cut;
                    }
                }
                wrapped.append(text.data(), cut);
                wrapped.push_back('\n');
                text.remove_prefix(cut + skipped);
            }
            wrapped.append(text.data(), text.size());
            return wrapped;
        }

        String PlaceText(StringView file, uint32_t line) {
            return line == 0 ? String(file) : String(Format("{}:{}", file, line));
        }

        /// A finding is a tool's output, and the system opener runs some files: only a file of a shader is opened
        bool IsShaderSource(StringView file) {
            return file.ends_with(ShaderContent::kSourceExtension) || file.ends_with(ShaderContent::kIncludeExtension) || file.ends_with(ShaderContent::kDescriptorExtension);
        }

    }  // namespace

    void ShadersPanelModel::Initialize() {
        Subscribe<EditorPreferencesChangedEvent, &ShadersPanelModel::OnPreferencesChanged>(this);
    }

    TypedRef ShadersPanelModel::GetObject() {
        return TypedRef::Of(_view);
    }

    const ShaderLibrary& ShadersPanelModel::Library() const {
        return _library != nullptr ? *_library : CoreManager::GetShaderLibrary();
    }

    const FileSystem& ShadersPanelModel::Files() const {
        return _files != nullptr ? *_files : CoreManager::GetFileSystem();
    }

    void ShadersPanelModel::SetSources(const ShaderLibrary& library, const FileSystem& files) {
        _library = &library;
        _files = &files;
        RebuildView();
    }

    void ShadersPanelModel::SetLauncher(Launcher launcher) {
        _launcher = std::move(launcher);
    }

    void ShadersPanelModel::OnPreferencesChanged(const EditorPreferencesChangedEvent& event) {
        _externalEditor = event.externalEditor;
    }

    void ShadersPanelModel::Update() {
        if (_builtRevision != Library().GetProblemsRevision()) {
            RebuildView();
        }
    }

    bool ShadersPanelModel::RunCommand(StringView id, StringView argument) {
        const PoolString open = EditorCommandIds::kShadersOpen;
        if (id != open.ToStringView()) {
            return false;
        }
        const auto row = eastl::find_if(_view.problems.begin(), _view.problems.end(), [argument](const ShaderProblemRow& known) { return StringView(known.location) == argument; });
        if (row != _view.problems.end() && row->canOpen) {
            Open(*row);
        }
        return true;
    }

    void ShadersPanelModel::Open(const ShaderProblemRow& row) {
        const Path path = Files().ResolvePath(row.file);
        if (path.Empty()) {
            LOG_WARNING("Shaders: there is no file '{}'", row.file);
            return;
        }
        // An error with no line opens the file at its top
        const uint32_t line = eastl::max(row.line, 1u);
        String error;
        const bool opened = _launcher ? _launcher(_externalEditor, path.CStr(), line, error) : LaunchEditor(_externalEditor, path.CStr(), line, error);
        if (!opened) {
            LOG_WARNING("Shaders: cannot open {}:{}: {}", path.View(), line, error);
        }
    }

    void ShadersPanelModel::RebuildView() {
        _view.problems.clear();
        for (const ShaderProblem& problem : Library().GetProblems()) {
            for (const String& finding : problem.findings) {
                for (ShaderDiagnostic& diagnostic : ParseShaderDiagnostics(finding, problem.descriptorFile)) {
                    ShaderProblemRow& row = _view.problems.emplace_back();
                    row.shader = String(problem.id.ToStringView());
                    row.place = PlaceText(PathFilename(diagnostic.file), diagnostic.line);
                    row.location = PlaceText(diagnostic.file, diagnostic.line);
                    row.message = WrapMessage(diagnostic.message);
                    row.canOpen = IsShaderSource(diagnostic.file);
                    row.file = std::move(diagnostic.file);
                    row.line = diagnostic.line;
                }
            }
        }
        _view.hasProblems = !_view.problems.empty();
        _builtRevision = Library().GetProblemsRevision();
    }

}  // namespace BECore
