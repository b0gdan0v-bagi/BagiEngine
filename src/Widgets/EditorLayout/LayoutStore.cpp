#include "LayoutStore.h"

#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/Utils/AsciiText.h>
#include <Widgets/EditorLayout/EditorUserFile.h>

namespace BECore {

    namespace {

        bool IsNameChar(char c) {
            return AsciiText::IsNameCharacter(c) || c == ' ';
        }

        LayoutError MakeLayoutError(LayoutErrorKind kind, String detail) {
            return LayoutError{kind, std::move(detail)};
        }

    }  // namespace

    bool IsValidLayoutName(StringView name) {
        if (name.empty() || name.size() > kMaxLayoutNameLength || name.front() == ' ' || name.back() == ' ') {
            return false;
        }
        return std::ranges::all_of(name, IsNameChar) && !PathIsDeviceName(name);
    }

    bool LooksLikeLayoutText(StringView text) {
        constexpr StringView kDockingSection = "[Docking][Data]";
        return text.find(kDockingSection) != StringView::npos;
    }

    LayoutStore::LayoutStore(Path userDirectory) : _folder(userDirectory / kLayoutsFolderName) {}

    Path LayoutStore::PathOf(StringView name) const {
        return _folder / Format("{}{}", name, kLayoutExtension);
    }

    std::expected<void, LayoutError> LayoutStore::Save(StringView name, StringView text) {
        if (!IsValidLayoutName(name)) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::InvalidName, Format("'{}' is not a valid layout name", name)));
        }
        if (text.empty()) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::EmptyText, "A layout with no text would not load back"));
        }
        const Path path = PathOf(name);
        // Its text could not be copied to `.bak`, so it is not replaced
        if (const UserFileRead now = ReadUserFile(path); now.state == UserFileState::Unreadable) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::WriteFailed, Format("Layout '{}' is not saved: {}", name, now.error)));
        }
        // Every save that changes the file takes a copy, so there is nothing to remember about this one
        static_cast<void>(KeepReplacedText(path, text));
        const std::expected<void, String> written = WriteFileAtomically(path, text);
        if (!written) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::WriteFailed, written.error()));
        }
        return {};
    }

    std::expected<String, LayoutError> LayoutStore::Load(StringView name) const {
        if (!IsValidLayoutName(name)) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::InvalidName, Format("'{}' is not a valid layout name", name)));
        }
        const Path path = PathOf(name);
        if (!GetFileInfo(path)) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::NotFound, Format("There is no layout '{}'", name)));
        }
        std::expected<String, String> text = ReadTextFile(path);
        if (!text) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::ReadFailed, text.error()));
        }
        return std::move(*text);
    }

    std::expected<void, LayoutError> LayoutStore::Delete(StringView name) {
        if (!IsValidLayoutName(name)) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::InvalidName, Format("'{}' is not a valid layout name", name)));
        }
        const Path path = PathOf(name);
        if (!GetFileInfo(path)) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::NotFound, Format("There is no layout '{}'", name)));
        }
        const std::expected<void, String> removed = RemoveFile(path);
        if (!removed) {
            return std::unexpected(MakeLayoutError(LayoutErrorKind::WriteFailed, Format("Cannot delete layout '{}': {}", name, removed.error())));
        }
        return {};
    }

    bool LayoutStore::Exists(StringView name) const {
        return IsValidLayoutName(name) && IsRegularFile(PathOf(name));
    }

    Vector<String> LayoutStore::List() const {
        Vector<String> names;
        // A folder that cannot be listed is an empty list
        static_cast<void>(WalkDirectory(_folder, WalkMode::Folder, [&names](StringView relative, FileKind kind) {
            if (kind != FileKind::File || PathExtension(relative) != kLayoutExtension) {
                return true;
            }
            const StringView stem = PathStem(relative);
            if (IsValidLayoutName(stem)) {
                names.push_back(String(stem.data(), stem.size()));
            }
            return true;
        }));
        std::sort(names.begin(), names.end());
        return names;
    }

}  // namespace BECore
