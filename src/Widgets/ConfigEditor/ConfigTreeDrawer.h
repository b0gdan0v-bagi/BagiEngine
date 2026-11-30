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
     * shows the staged value or else the file's, and a value the person confirms with Enter is handed to the caller: the drawer stages nothing.
     * Every ImGui id comes from the path of the node, so the ids of its controls sit under whatever the caller pushed.
     */
    class ConfigTreeDrawer {
    public:
        /// What takes a confirmed value; the address and the text live for the call
        using Confirm = FunctionRef<void(const ConfigTextAddress& address, StringView value)>;

        explicit ConfigTreeDrawer(const StagedChanges& staged) : _staged(staged) {}

        /// Draws @p root, the document element of a config; the node handles live for this call only
        void Draw(const XmlNode& root, Confirm confirm);

        /// Forgets what the field of @p key holds, so it shows the staged value or the file's again
        void Forget(StringView key);

        /// Forgets what the text fields hold: for another document, or the same one read again
        void Clear() {
            _textBuffers.clear();
        }

    private:
        /// The longest value a field holds, with its terminator
        static constexpr size_t kTextBufferSize = 256;
        using TextBuffer = Array<char, kTextBufferSize>;

        void RenderXmlNode(pugi::xml_node node, const ArenaString& nodePath, Confirm confirm);

        /// The address of a value of the element the walk is in
        [[nodiscard]] ConfigTextAddress AddressOf(StringView attribute, size_t textIndex) const;

        /// A text field under the id @p key, filled with @p value when first drawn; the entered text on the frame Enter confirms it, null otherwise
        const char* InputValue(StringView key, StringView value);

        const StagedChanges& _staged;
        Vector<uint32_t> _path;                    // of the element the walk of a draw is in
        HashMap<String, TextBuffer> _textBuffers;  // by key: a field keeps what is typed into it between frames
    };

}  // namespace BECore
