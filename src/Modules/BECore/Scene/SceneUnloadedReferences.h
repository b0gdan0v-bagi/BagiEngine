#pragma once

#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/Types/Types.h>
#include <pugixml.hpp>

namespace BECore {

    struct SceneWriteNote;

    /**
     * @brief The elements of a `<scene>` that brought references which did not load, held out of the way of a save's patch
     *
     * The live scene has nothing for them, so the patch would take them for removed nodes, or for changes once their files load again. A
     * placeholder stands where each was: no loader reads it, and it is no comment, so no element takes it along when it moves or goes. The
     * element of a reference is the `<node ref>`, or the whole patch element whose direct item it is: a `patch-add` without its item is
     * malformed, which would drop the reference around it.
     */
    class HeldReferences {
    public:
        /// Takes out of @p sceneEl one element per record of @p references that the text writes; a record that @p sceneEl holds no element
        /// for is ignored. @p references outlive this object
        void TakeOut(pugi::xml_node sceneEl, Span<const UnloadedReference> references);

        /// Puts the elements back where their placeholders stand in @p sceneEl; @p notes, when not null, gets one line per reference
        void PutBack(pugi::xml_node sceneEl, Vector<SceneWriteNote>* notes) const;

    private:
        struct Held {
            pugi::xml_node element;  // in _elements
            Vector<const UnloadedReference*> references;
        };

        pugi::xml_document _elements;
        Vector<Held> _held;
    };

}  // namespace BECore
