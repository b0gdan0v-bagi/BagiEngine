#include "Path.h"

#include <BECore/Utils/AsciiText.h>

namespace BECore {

    namespace {

        constexpr char kSeparator = '/';
        constexpr StringView kRootDirectory = "/";
        constexpr StringView kDot = ".";
        constexpr StringView kDotDot = "..";
        /// The folded names of a path that are kept without a heap block
        constexpr size_t kInlineNames = 16;
        /// The device names that take no number
        constexpr StringView kPlainDevices[] = {"con", "prn", "aux", "nul"};
        /// A numbered device is its port name and one digit
        constexpr size_t kDevicePortLength = 3;
        constexpr size_t kNumberedDeviceLength = kDevicePortLength + 1;
        /// The odd constant of the hash combine of boost (the golden ratio in 32 bits)
        constexpr size_t kHashCombine = 0x9e3779b9;
        constexpr size_t kHashShiftLeft = 6;
        constexpr size_t kHashShiftRight = 2;

        /// The length of the root name: a drive `C:` or the `//host` of a UNC path on Windows, nothing elsewhere
        size_t RootNameLength([[maybe_unused]] StringView text) {
#ifdef _WIN32
            const auto isAsciiLetter = [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'); };
            if (text.size() >= 2 && isAsciiLetter(text[0]) && text[1] == ':') {
                return 2;
            }
            if (text.size() >= 3 && PathIsSeparator(text[0]) && PathIsSeparator(text[1]) && !PathIsSeparator(text[2])) {
                size_t end = 2;
                while (end < text.size() && !PathIsSeparator(text[end])) {
                    ++end;
                }
                return end;
            }
#endif
            return 0;
        }

        /// A path cut into its generic-format parts: root name, root directory, relative part
        struct Parts {
            size_t rootNameEnd = 0;
            bool hasRootDirectory = false;
            /// Where the names start: past the root name and the separators of the root directory
            size_t relativeBegin = 0;
        };

        Parts Split(StringView text) {
            Parts parts;
            parts.rootNameEnd = RootNameLength(text);
            parts.hasRootDirectory = parts.rootNameEnd < text.size() && PathIsSeparator(text[parts.rootNameEnd]);
            parts.relativeBegin = parts.rootNameEnd;
            if (parts.hasRootDirectory) {
                while (parts.relativeBegin < text.size() && PathIsSeparator(text[parts.relativeBegin])) {
                    ++parts.relativeBegin;
                }
            }
            return parts;
        }

        /// The names of a relative part one by one; a part that ends in a separator ends in one more, empty name, as std's iterator does
        class NameCursor {
        public:
            explicit NameCursor(StringView relative) : _text(relative) {}

            bool Next(StringView& name) {
                if (_pos >= _text.size()) {
                    name = {};
                    const bool trailing = _emitTrailing;
                    _emitTrailing = false;
                    return trailing;
                }
                const size_t start = _pos;
                while (_pos < _text.size() && !PathIsSeparator(_text[_pos])) {
                    ++_pos;
                }
                name = _text.substr(start, _pos - start);
                const size_t nameEnd = _pos;
                while (_pos < _text.size() && PathIsSeparator(_text[_pos])) {
                    ++_pos;
                }
                _emitTrailing = _pos > nameEnd && _pos >= _text.size();
                return true;
            }

        private:
            StringView _text;
            size_t _pos = 0;
            bool _emitTrailing = false;
        };

        /**
         * The names of @p relative (what follows the root) with `.`, `..` and runs of separators folded into @p kept; a `..` stays only
         * where it has no name to cancel and no root directory to stop at. True when the folded path ends in a separator.
         */
        bool FoldNames(StringView relative, bool hasRootDirectory, SmallVector<StringView, kInlineNames>& kept) {
            // After a "." or a ".." that cancelled a name, and after a final empty name, the result ends in a separator (std: "a/b/.." is "a/")
            bool trailingSeparator = false;
            NameCursor names(relative);
            StringView name;
            while (names.Next(name)) {
                if (name.empty() || name == kDot) {
                    trailingSeparator = true;
                } else if (name == kDotDot) {
                    if (!kept.empty() && kept.back() != kDotDot) {
                        kept.pop_back();
                        trailingSeparator = true;
                    } else if (!hasRootDirectory) {
                        kept.push_back(name);
                        trailingSeparator = false;
                    }  // else: ".." above the root has nothing to cancel and goes away
                } else {
                    kept.push_back(name);
                    trailingSeparator = false;
                }
            }
            return trailingSeparator;
        }

        int CompareBytes(StringView left, StringView right) {
            const size_t common = eastl::min(left.size(), right.size());
            for (size_t i = 0; i < common; ++i) {
                const auto leftByte = static_cast<unsigned char>(left[i]);
                const auto rightByte = static_cast<unsigned char>(right[i]);
                if (leftByte != rightByte) {
                    return leftByte < rightByte ? -1 : 1;
                }
            }
            if (left.size() == right.size()) {
                return 0;
            }
            return left.size() < right.size() ? -1 : 1;
        }

        size_t CombineHash(size_t seed, size_t value) {
            return seed ^ (value + kHashCombine + (seed << kHashShiftLeft) + (seed >> kHashShiftRight));
        }

        bool HasFilename(StringView text) {
            return !PathFilename(text).empty();
        }

        bool IsConfinedName(StringView name) {
#ifdef _WIN32
            // "C:x" joined to a folder replaces the whole path, and Win32 trims trailing dots and spaces: ".. " names the parent
            if (name.find(':') != StringView::npos || (name != kDot && !name.empty() && name.find_first_not_of(". ") == StringView::npos)) {
                return false;
            }
#endif
            return name != kDotDot;
        }

    }  // namespace

    /// A backslash is a separator only where the OS says so (a POSIX name may hold it)
    bool PathIsSeparator(char ch) {
#ifdef _WIN32
        return ch == '/' || ch == '\\';
#else
        return ch == '/';
#endif
    }

    void PathToGenericSeparators([[maybe_unused]] String& text) {
#ifdef _WIN32
        for (char& ch : text) {
            if (ch == '\\') {
                ch = kSeparator;
            }
        }
#endif
    }

    StringView PathFilename(StringView path) {
        const Parts parts = Split(path);
        const StringView relative = path.substr(parts.relativeBegin);
        if (relative.empty() || PathIsSeparator(relative.back())) {
            return path.substr(path.size());
        }
        size_t start = relative.size();
        while (start > 0 && !PathIsSeparator(relative[start - 1])) {
            --start;
        }
        return relative.substr(start);
    }

    StringView PathParent(StringView path) {
        const Parts parts = Split(path);
        if (parts.relativeBegin >= path.size()) {
            return path;  // nothing but a root (or nothing): std returns the path itself
        }
        const size_t rootEnd = parts.rootNameEnd + (parts.hasRootDirectory ? 1 : 0);
        size_t end = path.size() - PathFilename(path).size();
        while (end > rootEnd && PathIsSeparator(path[end - 1])) {
            --end;
        }
        return path.substr(0, end);
    }

    StringView PathStem(StringView path) {
        const StringView name = PathFilename(path);
        const size_t dot = name.rfind('.');
        if (name == kDot || name == kDotDot || dot == StringView::npos || dot == 0) {
            return name;
        }
        return name.substr(0, dot);
    }

    StringView PathExtension(StringView path) {
        const StringView name = PathFilename(path);
        const size_t dot = name.rfind('.');
        if (name == kDot || name == kDotDot || dot == StringView::npos || dot == 0) {
            return path.substr(path.size());
        }
        return name.substr(dot);
    }

    bool PathIsNetwork(StringView path) {
        const auto isEitherSeparator = [](char ch) { return ch == '/' || ch == '\\'; };
        return path.size() >= 2 && isEitherSeparator(path[0]) && isEitherSeparator(path[1]);
    }

    bool PathIsAbsolute(StringView path) {
        const Parts parts = Split(path);
#ifdef _WIN32
        return parts.rootNameEnd > 0 && parts.hasRootDirectory;
#else
        return parts.hasRootDirectory;
#endif
    }

    StringView PathRelativeTo(StringView path, StringView base) {
        if (path.size() <= base.size() || path.substr(0, base.size()) != base) {
            return {};
        }
        size_t start = base.size();
        const bool baseEndsInSeparator = !base.empty() && PathIsSeparator(base.back());
        if (!baseEndsInSeparator && !PathIsSeparator(path[start])) {
            return {};  // "<base>x/y" is a sibling folder of the base
        }
        while (start < path.size() && PathIsSeparator(path[start])) {
            ++start;
        }
        return path.substr(start);
    }

    bool PathIsUnder(StringView path, StringView root) {
        if (path.empty() || root.empty()) {
            return false;
        }
        const Parts pathParts = Split(path);
        const Parts rootParts = Split(root);
        if (CompareBytes(path.substr(0, pathParts.rootNameEnd), root.substr(0, rootParts.rootNameEnd)) != 0 || pathParts.hasRootDirectory != rootParts.hasRootDirectory) {
            return false;
        }
        SmallVector<StringView, kInlineNames> pathNames;
        SmallVector<StringView, kInlineNames> rootNames;
        FoldNames(path.substr(pathParts.relativeBegin), pathParts.hasRootDirectory, pathNames);
        FoldNames(root.substr(rootParts.relativeBegin), rootParts.hasRootDirectory, rootNames);
        if (pathNames.size() < rootNames.size() || !eastl::equal(rootNames.begin(), rootNames.end(), pathNames.begin())) {
            return false;
        }
        // A ".." that is left right after the root's names climbs above the root: "../x" is not under "."
        return pathNames.size() == rootNames.size() || pathNames[rootNames.size()] != kDotDot;
    }

    bool PathIsConfined(StringView relativePath) {
        // The OS cuts a path at a NUL byte, so the names checked here would not be the names it opens
        if (relativePath.empty() || relativePath.find('\0') != StringView::npos) {
            return false;
        }
        StringView rest = relativePath;
        while (!rest.empty()) {
            size_t length = 0;
            while (length < rest.size() && !PathIsSeparator(rest[length])) {
                ++length;
            }
            const StringView name = rest.substr(0, length);
            if (name.empty() || !IsConfinedName(name)) {
                return false;
            }
            rest.remove_prefix(length < rest.size() ? length + 1 : length);
        }
        return true;
    }

    bool PathIsDeviceName(StringView name) {
        const StringView stem = AsciiText::Trim(name.substr(0, name.find('.')), " ");
        for (const StringView device : kPlainDevices) {
            if (AsciiText::EqualsIgnoreCase(stem, device)) {
                return true;
            }
        }
        if (stem.size() != kNumberedDeviceLength || !AsciiText::IsDigit(stem.back())) {
            return false;
        }
        const StringView port = stem.substr(0, kDevicePortLength);
        return AsciiText::EqualsIgnoreCase(port, "com") || AsciiText::EqualsIgnoreCase(port, "lpt");
    }

    int PathCompare(StringView left, StringView right) {
        const Parts leftParts = Split(left);
        const Parts rightParts = Split(right);
        if (const int order = CompareBytes(left.substr(0, leftParts.rootNameEnd), right.substr(0, rightParts.rootNameEnd)); order != 0) {
            return order;
        }
        if (leftParts.hasRootDirectory != rightParts.hasRootDirectory) {
            return leftParts.hasRootDirectory ? 1 : -1;
        }
        NameCursor leftNames(left.substr(leftParts.relativeBegin));
        NameCursor rightNames(right.substr(rightParts.relativeBegin));
        for (;;) {
            StringView leftName;
            StringView rightName;
            const bool hasLeft = leftNames.Next(leftName);
            const bool hasRight = rightNames.Next(rightName);
            if (!hasLeft || !hasRight) {
                return static_cast<int>(hasLeft) - static_cast<int>(hasRight);
            }
            if (const int order = CompareBytes(leftName, rightName); order != 0) {
                return order;
            }
        }
    }

    size_t PathHash(StringView path) {
        const Parts parts = Split(path);
        size_t hash = eastl::hash<StringView>{}(path.substr(0, parts.rootNameEnd));
        hash = CombineHash(hash, parts.hasRootDirectory ? 1 : 0);
        NameCursor names(path.substr(parts.relativeBegin));
        StringView name;
        while (names.Next(name)) {
            hash = CombineHash(hash, eastl::hash<StringView>{}(name));
        }
        return hash;
    }

    void Path::ToGenericSeparators() {
        PathToGenericSeparators(_text);
    }

    void Path::Append(StringView other) {
        // A right side that views this text: the separator may move the buffer, and a drive's resize cuts it, before the view is read
        if (other.data() >= _text.data() && other.data() < _text.data() + _text.size()) {
            const String copy(other.data(), other.size());
            Append(StringView(copy.data(), copy.size()));
            return;
        }
        const Parts otherParts = Split(other);
        const Parts ownParts = Split(View());
        const StringView otherRoot = other.substr(0, otherParts.rootNameEnd);
        if (PathIsAbsolute(other) || (!otherRoot.empty() && otherRoot != View().substr(0, ownParts.rootNameEnd))) {
            _text.assign(other.data(), other.size());
            return;
        }
        if (otherParts.hasRootDirectory) {
            _text.resize(ownParts.rootNameEnd);  // "C:" / "/x" is "C:/x"
        } else if (HasFilename(View())) {
            _text.push_back(kSeparator);
        }
        const StringView rest = other.substr(otherParts.rootNameEnd);
        _text.append(rest.data(), rest.size());
    }

    Path& Path::operator/=(StringView other) {
#ifdef _WIN32
        Append(Path(other).View());
#else
        Append(other);
#endif
        return *this;
    }

    Path Path::ReplaceExtension(StringView extension) const {
        const StringView old = PathExtension(View());
        Path result;
        result._text.assign(_text.data(), _text.size() - old.size());
        if (!extension.empty() && extension.front() != '.') {
            result._text.push_back('.');
        }
        result._text.append(extension.data(), extension.size());
        result.ToGenericSeparators();
        return result;
    }

    Path Path::LexicallyNormal() const {
        if (_text.empty()) {
            return {};
        }
        const StringView text = View();
        const Parts parts = Split(text);
        SmallVector<StringView, kInlineNames> kept;
        const bool trailingSeparator = FoldNames(text.substr(parts.relativeBegin), parts.hasRootDirectory, kept);

        Path result;
        result._text.assign(text.data(), parts.rootNameEnd);
        if (parts.hasRootDirectory) {
            result._text.append(kRootDirectory.data(), kRootDirectory.size());
        }
        for (size_t i = 0; i < kept.size(); ++i) {
            if (i > 0) {
                result._text.push_back(kSeparator);
            }
            result._text.append(kept[i].data(), kept[i].size());
        }
        if (trailingSeparator && !kept.empty() && kept.back() != kDotDot) {
            result._text.push_back(kSeparator);
        }
        if (result._text.empty()) {
            result._text.assign(kDot.data(), kDot.size());
        }
        result.ToGenericSeparators();
        return result;
    }

}  // namespace BECore
