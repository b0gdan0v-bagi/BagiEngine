#include "ProjectFolders.h"

#include <BECore/Utils/AsciiText.h>
#include <SDL3/SDL_filesystem.h>

namespace BECore {

    namespace {

        constexpr StringView kProjectsFolderName = "Bagi";
        /// What a file system of some platform refuses in the name of a folder
        constexpr StringView kNotInFolderNames = "/\\:*?\"<>|";

    }  // namespace

    String FolderNameOf(StringView name) {
        String result(AsciiText::Trim(name, " "));
        for (char& symbol : result) {
            if (AsciiText::IsControl(symbol) || kNotInFolderNames.find(symbol) != StringView::npos) {
                symbol = '-';
            }
        }
        // A leading dot hides a folder, and Windows drops a trailing one
        const size_t first = result.find_first_not_of('.');
        if (first == String::npos) {
            return {};
        }
        return result.substr(first, result.find_last_not_of('.') - first + 1);
    }

    Path ComparableFolder(const Path& folder) {
        const Path normal = folder.LexicallyNormal();
        StringView text = normal.View();
        while (text.size() > 1 && text.ends_with('/')) {
            text.remove_suffix(1);
        }
        return Path(text);
    }

    Path DocumentsProjectsFolder() {
        const char* documents = SDL_GetUserFolder(SDL_FOLDER_DOCUMENTS);
        if (documents == nullptr) {
            documents = SDL_GetUserFolder(SDL_FOLDER_HOME);
        }
        return documents != nullptr ? Path(StringView(documents)) / kProjectsFolderName : Path();
    }

}  // namespace BECore
