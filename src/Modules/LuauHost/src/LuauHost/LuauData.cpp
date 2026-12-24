#include "LuauData.h"

#include <BECore/Reflection/IDeserializer.h>
#include <BECore/Reflection/ISerializer.h>
#include <EASTL/sort.h>
#include <cmath>

namespace BECore {

    namespace {

        constexpr StringView kTypeAttribute = "type";
        constexpr StringView kValueAttribute = "value";
        constexpr StringView kXAttribute = "x";
        constexpr StringView kYAttribute = "y";
        constexpr StringView kZAttribute = "z";
        constexpr StringView kKeyAttribute = "key";
        constexpr StringView kIndexAttribute = "index";
        constexpr StringView kEntriesElement = "entries";
        constexpr StringView kEntryElement = "entry";

        bool IsKeyBefore(const LuauDataEntry& left, const LuauDataEntry& right) {
            if (left.name.has_value() != right.name.has_value()) {
                return !left.name.has_value();
            }
            return left.name ? *left.name < *right.name : left.index < right.index;
        }

        bool IsSameKey(const LuauDataEntry& left, const LuauDataEntry& right) {
            return !IsKeyBefore(left, right) && !IsKeyBefore(right, left);
        }

        /// Into the object or element that is open
        void WriteValue(ISerializer& serializer, const LuauData& data) {
            serializer.WriteAttribute(kTypeAttribute, EnumUtils<LuauDataKind>::ToString(data.kind));
            switch (data.kind) {
                case LuauDataKind::Boolean:
                    serializer.WriteAttribute(kValueAttribute, data.boolean);
                    break;
                case LuauDataKind::Number:
                    serializer.WriteAttribute(kValueAttribute, data.number);
                    break;
                case LuauDataKind::Text:
                    serializer.WriteAttribute(kValueAttribute, StringView(data.text.data(), data.text.size()));
                    break;
                case LuauDataKind::Float3:
                    serializer.WriteAttribute(kXAttribute, data.vector.x);
                    serializer.WriteAttribute(kYAttribute, data.vector.y);
                    serializer.WriteAttribute(kZAttribute, data.vector.z);
                    break;
                case LuauDataKind::Table: {
                    size_t count = data.entries.size();
                    if (!serializer.BeginArray(kEntriesElement, kEntryElement, count)) {
                        break;
                    }
                    for (const LuauDataEntry& entry : data.entries) {
                        if (!serializer.BeginArrayElement()) {
                            continue;
                        }
                        if (entry.name) {
                            serializer.WriteAttribute(kKeyAttribute, StringView(entry.name->data(), entry.name->size()));
                        } else {
                            serializer.WriteAttribute(kIndexAttribute, entry.index);
                        }
                        WriteValue(serializer, entry.value);
                        serializer.EndArrayElement();
                    }
                    serializer.EndArray();
                    break;
                }
            }
        }

        /// What one value may still hold, spent as it is read
        struct Budget {
            size_t entries = kMaxLuauDataEntries;
            size_t textBytes = kMaxLuauDataTextBytes;

            bool TakeText(const String& text) {
                if (text.size() > textBytes) {
                    return false;
                }
                textBytes -= text.size();
                return true;
            }
        };

        bool ReadValue(IDeserializer& deserializer, LuauData& data, Budget& budget, size_t depth);

        bool ReadEntries(IDeserializer& deserializer, LuauData& data, Budget& budget, size_t depth) {
            size_t count = 0;
            if (depth > kMaxLuauDataDepth || !deserializer.BeginArray(kEntriesElement, kEntryElement, count) || count > budget.entries) {
                return false;
            }
            budget.entries -= count;
            data.entries.resize(count);
            for (LuauDataEntry& entry : data.entries) {
                if (!deserializer.BeginArrayElement()) {
                    return false;
                }
                String name;
                if (deserializer.ReadAttribute(kKeyAttribute, name)) {
                    if (!budget.TakeText(name)) {
                        return false;
                    }
                    entry.name = std::move(name);
                } else if (!deserializer.ReadAttribute(kIndexAttribute, entry.index)) {
                    return false;
                }
                if (!ReadValue(deserializer, entry.value, budget, depth)) {
                    return false;
                }
                deserializer.EndArrayElement();
            }
            deserializer.EndArray();
            SortLuauDataEntries(data.entries);
            return eastl::adjacent_find(data.entries.begin(), data.entries.end(), &IsSameKey) == data.entries.end();
        }

        /// From the object or element that is open, inside @p depth tables
        bool ReadValue(IDeserializer& deserializer, LuauData& data, Budget& budget, size_t depth) {
            String type;
            if (!deserializer.ReadAttribute(kTypeAttribute, type)) {
                return false;
            }
            data.kind = EnumUtils<LuauDataKind>::FromString(StringView(type.data(), type.size()));
            switch (data.kind) {
                case LuauDataKind::Boolean:
                    return deserializer.ReadAttribute(kValueAttribute, data.boolean);
                case LuauDataKind::Number:
                    return deserializer.ReadAttribute(kValueAttribute, data.number) && std::isfinite(data.number);
                case LuauDataKind::Text:
                    return deserializer.ReadAttribute(kValueAttribute, data.text) && budget.TakeText(data.text);
                case LuauDataKind::Float3:
                    return deserializer.ReadAttribute(kXAttribute, data.vector.x) && deserializer.ReadAttribute(kYAttribute, data.vector.y) && deserializer.ReadAttribute(kZAttribute, data.vector.z) &&
                           std::isfinite(data.vector.x) && std::isfinite(data.vector.y) && std::isfinite(data.vector.z);
                case LuauDataKind::Table:
                    return ReadEntries(deserializer, data, budget, depth + 1);
                default:
                    return false;
            }
        }

    }  // namespace

    void SortLuauDataEntries(Vector<LuauDataEntry>& entries) {
        eastl::sort(entries.begin(), entries.end(), &IsKeyBefore);
    }

    void WriteLuauData(ISerializer& serializer, StringView name, const LuauData& data) {
        if (serializer.BeginObject(name)) {
            WriteValue(serializer, data);
            serializer.EndObject();
        }
    }

    bool ReadLuauData(IDeserializer& deserializer, StringView name, LuauData& data) {
        if (!deserializer.BeginObject(name)) {
            return false;
        }
        Budget budget;
        const bool read = ReadValue(deserializer, data, budget, 0);
        deserializer.EndObject();
        return read;
    }

}  // namespace BECore
