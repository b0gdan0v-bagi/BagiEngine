#include "SceneControlPutRules.h"

#include <BECore/Control/ControlProperty.h>
#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneControl.h>
#include <BECore/Scene/SceneControlTarget.h>
#include <EASTL/algorithm.h>
#include <EASTL/sort.h>

namespace BECore {

    namespace {

        /// The findings of one load that a refusal names; a client fixes these and asks again for the rest
        constexpr size_t kMaxShownFaults = 5;

        /// A value below a `readonly` or `hidden` field
        struct ProtectedValue {
            String text;  // the place and the value
            bool hidden = false;
        };

        /// Lists the values a client may not write below one field of an object; changes nothing
        class ProtectedValueVisitor final : public IPropertyVisitor {
        public:
            ProtectedValueVisitor(StringView field, Vector<ProtectedValue>& values) : _field(field), _values(values) {}

            bool Visit(StringView name, bool& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, int8_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, uint8_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, int16_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, uint16_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, int32_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, uint32_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, int64_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, uint64_t& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, float& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, double& value) override {
                return Note(name, value);
            }
            bool Visit(StringView name, PoolString& value) override {
                return Note(name, value.ToStringView());
            }
            bool Visit(StringView name, String& value) override {
                return Note(name, StringView(value));
            }
            bool VisitEnum(StringView name, const StringView* /*enumNames*/, size_t /*enumCount*/, size_t& selectedIndex) override {
                return Note(name, selectedIndex);
            }

            bool BeginCompound(StringView name) override {
                Enter(name);
                _places.push_back(_place.size());
                _place.append(name.data(), name.size());
                _place.push_back('.');
                return true;
            }

            void EndCompound() override {
                _place.resize(_places.back());
                _places.pop_back();
            }

            bool BeginList(StringView name, const ListInfo& info) override {
                Note(name, info.size);
                return BeginCompound(name);
            }

            bool VisitPresence(StringView name, bool& present) override {
                return Note(name, present);
            }

            bool VisitAlternative(StringView name, size_t /*count*/, size_t& index) override {
                return Note(name, index);
            }

            void VisitSealedList(StringView name, const ListInfo& info, ListRequest& /*request*/) override {
                Note(name, info.size);
            }

            void BeginField(const FieldAttributes& attributes) override {
                _fields.push_back(attributes);
            }

            void EndField() override {
                _fields.pop_back();
            }

            bool ShowsHidden() const override {
                return true;
            }

        private:
            /// The first call of a field of the object itself says which one it is
            void Enter(StringView name) {
                if (_fields.size() == 1 && _places.empty()) {
                    _isWanted = name == _field;
                }
            }

            template <typename T>
            bool Note(StringView name, const T& value) {
                Enter(name);
                const bool hidden = eastl::any_of(_fields.begin(), _fields.end(), [](const FieldAttributes& field) { return field.hidden; });
                const bool readOnly = eastl::any_of(_fields.begin(), _fields.end(), [](const FieldAttributes& field) { return field.readOnly; });
                if (_isWanted && (hidden || readOnly)) {
                    _values.push_back({Format("{}{}={}", StringView(_place), name, value), hidden});
                }
                return false;
            }

            StringView _field;
            Vector<ProtectedValue>& _values;
            SmallVector<FieldAttributes, 8> _fields;  // of the open fields
            SmallVector<size_t, 8> _places;           // the length of _place before each open compound
            String _place;
            bool _isWanted = false;
        };

        /// The values of one kind of protection below @p field of @p object
        Vector<String> ProtectedValuesOf(const TypedRef& object, StringView field, bool hidden) {
            Vector<ProtectedValue> values;
            if (object && object.type->acceptVisitor != nullptr) {
                ProtectedValueVisitor visitor(field, values);
                object.type->acceptVisitor(object.object, visitor);
            }
            Vector<String> found;
            for (ProtectedValue& value : values) {
                if (value.hidden == hidden) {
                    found.push_back(eastl::move(value.text));
                }
            }
            // A map is visited in an order of its own, which two equal ones need not share
            eastl::sort(found.begin(), found.end());
            return found;
        }

        std::unexpected<ControlError> Refused(PropertyErrorCode code, StringView path, StringView field) {
            const StringView mark = code == PropertyErrorCode::hidden ? "hidden" : "readonly";
            return std::unexpected(MakePropertyControlError({code, Format("{}.{}: the field is, or holds, a {} one, which a client does not change", path, field, mark)}));
        }

    }  // namespace

    ControlError MakeSnapshotError(StringView path, StringView reason) {
        return MakeControlError(SceneControlErrors::kBadSnapshot, path.empty() ? String(reason) : Format("{}: {}", path, reason));
    }

    ControlError MakeLoadError(StringView path, Span<const DeserializeError> faults, bool refusedName) {
        String message;
        const size_t shown = eastl::min(faults.size(), kMaxShownFaults);
        for (size_t i = 0; i < shown; ++i) {
            const DeserializeError& fault = faults[i];
            const String place = fault.path.empty() ? String(path) : path.empty() ? fault.path : Format("{}.{}", path, StringView(fault.path));
            if (i > 0) {
                message += " | ";
            }
            message += MakeSnapshotError(place, fault.errorMessage).message;
        }
        if (shown < faults.size()) {
            message += Format(" | and {} more", faults.size() - shown);
        }
        if (faults.empty()) {
            message = MakeSnapshotError(path, "a name is not one the program knows").message;
        }
        if (refusedName) {
            return MakePropertyControlError({PropertyErrorCode::interning, std::move(message)});
        }
        return MakeControlError(SceneControlErrors::kBadSnapshot, std::move(message));
    }

    std::expected<void, ControlError> RequireMayDisableInPut(const IComponent& component, bool wasEnabled, bool enabled, StringView path) {
        if (auto allowed = RequireMayDisable(component, wasEnabled, enabled); !allowed) {
            return std::unexpected(MakePropertyControlError({allowed.error().code, Format("{}.{}", path, StringView(allowed.error().message))}));
        }
        return {};
    }

    std::expected<void, ControlError> RequireWritable(const FieldDesc& field, const TypedRef& from, const TypedRef& to, StringView path) {
        if (field.attributes.hidden) {
            return Refused(PropertyErrorCode::hidden, path, field.name);
        }
        if (field.attributes.readOnly) {
            return Refused(PropertyErrorCode::read_only, path, field.name);
        }
        for (const bool hidden : {true, false}) {
            if (ProtectedValuesOf(from, field.name, hidden) != ProtectedValuesOf(to, field.name, hidden)) {
                return Refused(hidden ? PropertyErrorCode::hidden : PropertyErrorCode::read_only, path, field.name);
            }
        }
        return {};
    }

}  // namespace BECore
