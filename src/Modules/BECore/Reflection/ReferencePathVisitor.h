#pragma once

#include <BECore/Reflection/IPropertyVisitor.h>
#include <BECore/Types/Types.h>

namespace BECore {

    /**
     * @brief The base of a visitor that looks for the references of an object: it keeps the property path of the place it is at and changes nothing
     *
     * A subclass answers `VisitReference` and overrides the visits of the plain values it reads. @p TText is the text of the path: a fixed one keeps a walk
     * of a tree from allocating.
     */
    template <typename TText>
    class ReferencePathVisitor : public IPropertyVisitor {
    public:
        bool Visit(StringView /*name*/, bool& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, int8_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, uint8_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, int16_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, uint16_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, int32_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, uint32_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, int64_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, uint64_t& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, float& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, double& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, PoolString& /*value*/) override {
            return false;
        }
        bool Visit(StringView /*name*/, String& /*value*/) override {
            return false;
        }

        bool BeginCompound(StringView name) override {
            _places.push_back(_place.size());
            Append(_place, name);
            return true;
        }

        void EndCompound() override {
            _place.resize(_places.back());
            _places.pop_back();
        }

        // A hidden field is saved and read like any other, so its reference counts
        bool ShowsHidden() const override {
            return true;
        }

    protected:
        ReferencePathVisitor() = default;

        /// A list element is labelled `[i]` and takes no dot
        template <typename TPath>
        static void Append(TPath& path, StringView name) {
            if (!path.empty() && !name.starts_with('[')) {
                path.push_back('.');
            }
            path.append(name.data(), name.size());
        }

        SmallVector<size_t, 8> _places;  // the length of _place before each open compound
        TText _place;
    };

}  // namespace BECore
