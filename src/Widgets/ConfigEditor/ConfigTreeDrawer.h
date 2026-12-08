#pragma once

#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <cstdint>

// Forward declaration - avoid including pugixml in header
namespace pugi {
    class xml_node;
}

namespace BECore {

    class StagedChanges;
    class XmlNode;
    struct ConfigTextAddress;

    /**
     * @brief Draws the XML tree of one config as ImGui tree nodes with a text field per attribute and text
     *
     * The text mode of the Config Editor (the slot `configTree`): the tree is as deep as the file, which a format of elements cannot say. A field
     * shows the staged value or else the file's, and a value the person confirms with Enter is handed to the caller: the drawer stages nothing, and text
     * left without Enter is gone with the focus.
     * Every ImGui id comes from the path of the node, so the ids of its controls sit under whatever the caller pushed.
     */
    class ConfigTreeDrawer {
    public:
        /// What takes a confirmed value; the address and the text live for the call
        using Confirm = FunctionRef<void(const ConfigTextAddress& address, StringView value)>;

        /// Draws @p root, the document element of a config, with the values of @p staged over the file's; the node handles live for this call only
        void Draw(const XmlNode& root, const StagedChanges& staged, Confirm confirm);

    private:
        void RenderXmlNode(pugi::xml_node node, const ArenaString& nodePath, const StagedChanges& staged, Confirm confirm);

        /// The address of a value of the element the walk is in
        [[nodiscard]] ConfigTextAddress AddressOf(StringView attribute, size_t textIndex) const;

        /// A text field under the id @p key showing @p value; the entered text, good until the next field, on the frame Enter confirms it, null otherwise
        const char* InputValue(StringView key, StringView value);

        Vector<uint32_t> _path;  // of the element the walk of a draw is in
        String _text;            // of the field being drawn, filled again for each: ImGui itself keeps what is typed into the active one
    };

}  // namespace BECore
