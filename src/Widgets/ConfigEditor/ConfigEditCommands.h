#pragma once

#include <BECore/Edit/CommandHistory.h>
#include <BECore/Edit/ReflectedEditState.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/EnumUtils.h>
#include <cstddef>
#include <cstdint>

namespace BECore {

    /// What a command of the Config Editor changes, and so which class it is
    CORE_ENUM(ConfigEditKind, uint8_t, Fields, Enabled, Type, List, Text)

    /**
     * @brief The base of the commands in the Config Editor's history: its owner casts an `IEditCommand` to it and goes by the kind
     *
     * A command is data: it names what it changes and holds no pugixml handle and no pointer to an object, so it outlives both.
     */
    class ConfigEditCommand : public IEditCommand {
    public:
        [[nodiscard]] ConfigEditKind GetKind() const {
            return _kind;
        }

    protected:
        explicit ConfigEditCommand(ConfigEditKind kind) : _kind(kind) {}

    private:
        ConfigEditKind _kind;
    };

    /// Names an object of a ReflectedConfigDocument: the root's own object, or an element of a factory list
    struct ConfigObjectAddress {
        /// Index into `ReflectedConfigDocument::GetLists()`; empty for the root's own object
        Optional<size_t> list;
        size_t element = 0;

        [[nodiscard]] bool operator==(const ConfigObjectAddress&) const = default;
    };

    /// The change of fields of one object
    class ConfigFieldsCommand : public ConfigEditCommand {
    public:
        ConfigFieldsCommand(const ConfigObjectAddress& address, const TypeInfo& type, Vector<ReflectedFieldChange> changes)
            : ConfigEditCommand(ConfigEditKind::Fields), _address(address), _type(&type), _changes(eastl::move(changes)) {}

        [[nodiscard]] const ConfigObjectAddress& GetAddress() const {
            return _address;
        }

        /// The type the object had when the fields changed
        [[nodiscard]] const TypeInfo& GetType() const {
            return *_type;
        }

        [[nodiscard]] const Vector<ReflectedFieldChange>& GetChanges() const {
            return _changes;
        }

        [[nodiscard]] bool Absorb(IEditCommand& newer) override;

        [[nodiscard]] bool HasNoChange() const override {
            return _changes.empty();
        }

    private:
        ConfigObjectAddress _address;
        const TypeInfo* _type;  // registry data
        Vector<ReflectedFieldChange> _changes;
    };

    /// The `enabled` box of an element whose type does not reflect it, ticked or cleared
    class ConfigEnabledCommand : public ConfigEditCommand {
    public:
        ConfigEnabledCommand(const ConfigObjectAddress& address, const TypeInfo& type, bool enabledAfter)
            : ConfigEditCommand(ConfigEditKind::Enabled), _address(address), _type(&type), _enabledAfter(enabledAfter) {}

        [[nodiscard]] const ConfigObjectAddress& GetAddress() const {
            return _address;
        }

        [[nodiscard]] const TypeInfo& GetType() const {
            return *_type;
        }

        [[nodiscard]] bool IsEnabled(EditSide side) const {
            return side == EditSide::After ? _enabledAfter : !_enabledAfter;
        }

    private:
        ConfigObjectAddress _address;
        const TypeInfo* _type;  // registry data
        bool _enabledAfter;
    };

    /// All that an element of a factory list holds as an object of one type
    struct ConfigElementState {
        const TypeInfo* type = nullptr;  ///< Registry data
        bool enabled = true;
        Vector<ReflectedFieldText> fields;
    };

    /// An element made an object of another type
    class ConfigTypeCommand : public ConfigEditCommand {
    public:
        ConfigTypeCommand(const ConfigObjectAddress& address, ConfigElementState before, ConfigElementState after)
            : ConfigEditCommand(ConfigEditKind::Type), _address(address), _before(eastl::move(before)), _after(eastl::move(after)) {}

        [[nodiscard]] const ConfigObjectAddress& GetAddress() const {
            return _address;
        }

        [[nodiscard]] const ConfigElementState& GetState(EditSide side) const {
            return side == EditSide::Before ? _before : _after;
        }

    private:
        ConfigObjectAddress _address;
        ConfigElementState _before;
        ConfigElementState _after;
    };

    /**
     * @brief An element put into a factory list at a position, or taken out of it
     *
     * It holds the element whole as text, so an undo of a removal makes it again, also after a save has written the file without its node. It never
     * merges. The older steps name their elements by position as the list stood then; the history is a stack, so a step is applied only to the list as its
     * neighbours left it.
     */
    class ConfigListCommand : public ConfigEditCommand {
    public:
        /// @p address names the position the element is at after an insertion and before a removal, @p elementId the element itself (`Element::id`)
        ConfigListCommand(const ConfigObjectAddress& address, uint32_t elementId, ConfigElementState element, bool inserted)
            : ConfigEditCommand(ConfigEditKind::List), _address(address), _elementId(elementId), _element(eastl::move(element)), _inserted(inserted) {}

        [[nodiscard]] const ConfigObjectAddress& GetAddress() const {
            return _address;
        }

        [[nodiscard]] uint32_t GetElementId() const {
            return _elementId;
        }

        [[nodiscard]] const ConfigElementState& GetElement() const {
            return _element;
        }

        /// Whether applying the command to @p side leaves the element in the list
        [[nodiscard]] bool Holds(EditSide side) const {
            return side == EditSide::After ? _inserted : !_inserted;
        }

    private:
        ConfigObjectAddress _address;
        uint32_t _elementId;
        ConfigElementState _element;
        bool _inserted;
    };

    /// Names one value of a config edited as text: an attribute of an element, or one of its text nodes
    struct ConfigTextAddress {
        /// From the document element down to the element, each step an index among the element children
        Vector<uint32_t> path;
        /// The attribute; empty for a text node
        String attribute;
        /// Which of the text nodes of the element, when `attribute` is empty
        size_t textIndex = 0;
    };

    /// The change of one value of a config edited as text; the texts are those the editor shows, staged or of the file
    class ConfigTextCommand : public ConfigEditCommand {
    public:
        ConfigTextCommand(ConfigTextAddress address, String before, String after)
            : ConfigEditCommand(ConfigEditKind::Text), _address(eastl::move(address)), _before(eastl::move(before)), _after(eastl::move(after)) {}

        [[nodiscard]] const ConfigTextAddress& GetAddress() const {
            return _address;
        }

        [[nodiscard]] const String& GetText(EditSide side) const {
            return side == EditSide::Before ? _before : _after;
        }

    private:
        ConfigTextAddress _address;
        String _before;
        String _after;
    };

}  // namespace BECore
