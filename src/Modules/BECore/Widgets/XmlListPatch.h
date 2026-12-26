#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <pugixml.hpp>

namespace BECore {

    /// The two forms of one list of elements, and the file elements of the older one
    struct XmlListForms {
        /// What each element of the form the file is to hold is compared by, in order (equal text is an element left as written)
        Span<const String> now;
        /// The same of the form the file was read from
        Span<const String> was;
        /// The file's element of each of @ref was, in the same order: the caller finds them, and finds only the ones that are in @ref was
        Span<const pugi::xml_node> files;
        /// Optional, of the sizes of @ref now and @ref was: what makes two elements the same one that changed (a class and a name). A middle run of
        /// unequal lengths is aligned by them once more, and the elements that match are patched where they stand instead of made again
        Span<const String> nowKeys;
        Span<const String> wasKeys;
    };

    /**
     * @brief Edits the elements of one list in a file so that they say what @p forms.now says, and nothing else
     *
     * One algorithm for every hand-patched list (the shaped documents, the screens, the factory lists of XmlFieldDiff), so that a save keeps what the file holds besides the data
     * (comments, the order of attributes, an element the form does not hold) the same way everywhere:
     * - the head and the tail that the two forms share are left as the file spells them, never rewritten;
     * - in the middle the elements both forms hold, kept in order (the longest run), are cuts, and between two cuts a run of one length on each
     *   side is patched in place, any other run is taken out and made again where it was (never a whole rewrite of the list), except the elements
     *   of one key in it, if the caller gives keys: an element that changed and one that was added beside it are one patch and one new element;
     * - a table too large for the alignment makes the middle one run, so nothing is lost, only kept less.
     *
     * Equal forms touch nothing. @p forms.files of another count than @p forms.was is not the file the form was read from: nothing changes, and the
     * check of the save finds that the file does not load as the document.
     *
     * @param holder The element whose children are the list, or null when the list's wrapper is not in the file
     * @param makeHolder Makes the wrapper in the file; called only when an element is to be made and @p holder is null
     * @param patchInPlace Patches the file element `forms.files[wasIndex]` to the form element @p nowIndex (a run of one length: the two hold the
     *        same place in the list, so the callback may assume the file element reads as `forms.was[wasIndex]`)
     * @param build Appends the element of the form @p nowIndex, as the file is to hold it, to @p piece, an empty detached node; the function copies
     *        it to its place, so the callback needs no knowledge of where
     */
    void PatchListRuns(const XmlListForms& forms, pugi::xml_node holder, FunctionRef<pugi::xml_node()> makeHolder, FunctionRef<void(size_t wasIndex, size_t nowIndex)> patchInPlace,
                       FunctionRef<void(pugi::xml_node piece, size_t nowIndex)> build);

}  // namespace BECore
