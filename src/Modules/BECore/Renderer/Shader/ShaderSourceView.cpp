#include "ShaderSourceView.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Renderer/Shader/ShaderCache.h>
#include <BECore/Renderer/Shader/ShaderLibrary.h>

namespace BECore {

    namespace {

        constexpr StringView kViewFolderPrefix = "view-";

    }  // namespace

    std::expected<Vector<String>, String> ListShaderTexts(StringView folder) {
        Vector<String> names;
        const auto walked = WalkDirectory(folder, WalkMode::Folder, [&](StringView relative, FileKind kind) {
            const StringView extension = PathExtension(relative);
            if (kind == FileKind::File && (extension == ShaderContent::kSourceExtension || extension == ShaderContent::kIncludeExtension)) {
                names.emplace_back(relative);
            }
            return true;
        });
        if (!walked) {
            return std::unexpected(walked.error());
        }
        std::ranges::sort(names);
        return names;
    }

    ShaderSourceView::~ShaderSourceView() {
        if (!_folder.empty()) {
            static_cast<void>(RemoveTree(_folder));
        }
    }

    std::expected<void, String> ShaderSourceView::Open() {
        if (_original.sourcePath.empty() || _original.workFolder.empty() || _original.tools.slangc.empty()) {
            return {};
        }

        // Name to the real file of the top folder that has it
        HashMap<String, String> files;
        Vector<StringView> listed;
        bool shadowed = false;
        for (const String& folder : _original.includeFolders) {
            if (std::ranges::find(listed, StringView(folder)) != listed.end()) {
                continue;
            }
            listed.push_back(folder);
            // A folder that cannot be listed is left to the compiler, which cannot read it either
            const auto names = ListShaderTexts(folder);
            if (!names) {
                continue;
            }
            for (const String& name : *names) {
                if (files.find(name) == files.end()) {
                    files[name] = String((Path(StringView(folder)) / name).View());
                } else if (PathExtension(name) == ShaderContent::kIncludeExtension) {
                    shadowed = true;
                }
            }
        }
        if (!shadowed) {
            return {};
        }

        const String sourceName(PathFilename(_original.sourcePath));
        files[sourceName] = _original.sourcePath;

        const Path view = Path(StringView(_original.workFolder)) / Format("{}{}", kViewFolderPrefix, ShaderCache::UniqueName());
        if (const auto made = CreateDirectories(view.View()); !made) {
            return std::unexpected(Format("cannot make '{}': {}", view.View(), made.error()));
        }
        _folder = String(view.View());
        _copies.reserve(files.size());
        for (const auto& [name, realPath] : files) {
            String path((view / name).View());
            if (const auto copied = CopyFileTo(realPath, path); !copied) {
                return std::unexpected(Format("cannot copy '{}': {}", realPath, copied.error()));
            }
            _copies.push_back(Copy{std::move(path), realPath});
        }

        ShaderCompileRequest merged = _original;
        merged.sourcePath = String((view / sourceName).View());
        // First, so a file that a subfolder's include finds by name is the copy, and no file is read twice under two paths
        merged.includeFolders.insert(merged.includeFolders.begin(), _folder);
        // A `#line` would carry the path of the work folder into the code, and one shader has one set of bytes
        merged.lineDirectives = false;
        _merged = std::move(merged);
        return {};
    }

    String ShaderSourceView::NameRealFiles(String message) const {
        for (const Copy& copy : _copies) {
            for (size_t at = message.find(copy.path); at != String::npos; at = message.find(copy.path, at + copy.realPath.size())) {
                message.replace(at, copy.path.size(), copy.realPath);
            }
        }
        return message;
    }

}  // namespace BECore
