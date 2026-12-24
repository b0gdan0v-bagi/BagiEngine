#pragma once

#include <BECore/Config/XmlNode.h>
#include <BECore/Format/Format.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/PoolString/PoolStringMap.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UITidyMessage.h>
#include <BECore/Utils/FunctionRef.h>
#include <EASTL/algorithm.h>
#include <cstdint>

namespace BECore {

    /// The names and the problem texts of one kind of table file, for UIKeyedTables::LoadFromXml
    struct UIKeyedTablesSchema {
        StringView table;                           ///< the element of a table, and the word the problems call one
        StringView entry;                           ///< the element of an entry of a table
        StringView entries;                         ///< what the problems call the entries of a table
        StringView missingId;                       ///< the whole problem of a table with no id
        String (*unknownElement)(StringView name);  ///< the problem of a child of the root that is not a table
        StringView ignored{};                       ///< a child of the root the owner reads itself, no table and no problem; empty for none
    };

    /**
     * @brief Tables of values by key, found by id, one of them the default and one current: what UIThemes (colours by token) and UIStrings (texts by key) have in common.
     *
     * The first table that is added becomes the default, and the current table is the default one until SetCurrent() picks another. The version is the change counter of the owner:
     * this class moves it when the default or the effective table is changed and on Clear(), the owner calls Touch() when a value changes.
     */
    template <typename TValue>
    class UIKeyedTables {
    public:
        struct Table {
            PoolString id;
            UnorderedPoolMap<TValue> values;
        };

        explicit UIKeyedTables(uint64_t firstVersion) : _version(firstVersion) {}

        /// The table of @p id, added empty when there is none. The reference lasts until another table is added
        [[nodiscard]] Table& FindOrAdd(PoolString id) {
            for (Table& table : _tables) {
                if (table.id == id) {
                    return table;
                }
            }
            if (_default.Empty()) {
                _default = id;
            }
            _tables.push_back(Table{id, {}});
            _ids.push_back(id);
            return _tables.back();
        }

        [[nodiscard]] bool Has(PoolString id) const {
            return FindTable(id) != nullptr;
        }

        /// The value of @p key in the table @p id, with no fallback; null when there is none. Interns nothing
        [[nodiscard]] const TValue* FindValue(PoolString id, StringView key) const {
            const auto pooledKey = PoolString::Find(key);
            return pooledKey ? FindIn(FindTable(id), *pooledKey) : nullptr;
        }

        /// The entries of the table @p id; null when there is no table
        [[nodiscard]] const UnorderedPoolMap<TValue>* FindValues(PoolString id) const {
            const Table* table = FindTable(id);
            return table ? &table->values : nullptr;
        }

        /// Drops the value of @p key from the table @p id; false when there is none. The table stays. Interns nothing
        bool Remove(PoolString id, StringView key) {
            const auto pooledKey = PoolString::Find(key);
            if (!pooledKey) {
                return false;
            }
            for (Table& table : _tables) {
                if (table.id == id) {
                    return table.values.erase(*pooledKey) != 0;
                }
            }
            return false;
        }

        /// Drops the table @p id with its values, as the editor's undo of a table it added. Refused (false) for the default table and for an id with no table. Where the table was
        /// the current one, the default is current again, which moves the version. Interns nothing
        bool RemoveTable(PoolString id) {
            if (id == _default) {
                return false;
            }
            for (auto it = _tables.begin(); it != _tables.end(); ++it) {
                if (it->id != id) {
                    continue;
                }
                _tables.erase(it);
                _ids.erase(eastl::find(_ids.begin(), _ids.end(), id));
                if (_current == id) {
                    _current = PoolString{};
                    ++_version;
                }
                return true;
            }
            return false;
        }

        /// The value of @p key in the current table, else in the default one; null when neither has it. Interns nothing
        [[nodiscard]] const TValue* Lookup(StringView key) const {
            const auto pooledKey = PoolString::Find(key);
            return pooledKey ? Lookup(*pooledKey) : nullptr;
        }

        [[nodiscard]] const TValue* Lookup(PoolString key) const {
            for (const PoolString id : {GetCurrent(), _default}) {
                if (const TValue* value = FindIn(FindTable(id), key)) {
                    return value;
                }
            }
            return nullptr;
        }

        /// The ids of the tables, in the order they were added
        [[nodiscard]] const Vector<PoolString>& GetIds() const {
            return _ids;
        }

        [[nodiscard]] PoolString GetDefault() const {
            return _default;
        }

        /// Any id, with or without a table. @return whether the default changed
        bool SetDefault(PoolString id) {
            if (_default == id) {
                return false;
            }
            _default = id;
            ++_version;
            return true;
        }

        /// The effective table: the one SetCurrent() picked, else the default
        [[nodiscard]] PoolString GetCurrent() const {
            return _current.Empty() ? _default : _current;
        }

        /// @return false and nothing changed when there is no table of @p id
        bool SetCurrent(PoolString id) {
            if (!Has(id)) {
                return false;
            }
            if (GetCurrent() != id) {
                ++_version;
            }
            _current = id;
            return true;
        }

        void Clear() {
            _tables.clear();
            _ids.clear();
            _default = PoolString{};
            _current = PoolString{};
            ++_version;
        }

        void Touch() {
            ++_version;
        }

        [[nodiscard]] uint64_t GetVersion() const {
            return _version;
        }

        [[nodiscard]] const uint64_t* GetVersionCounter() const {
            return &_version;
        }

        /**
         * @brief Walks a table file: a root with a `default` attribute over tables with an `id` over entries
         * @param loadEntry validates one entry element of the table (its id as a name and as the text of the file) and stores it; false, with a problem added, when it stored nothing
         * @param setDefault the setter of the owner for the default the file names
         * @return the problems, each tidied to one short line. An empty node adds nothing
         */
        Vector<String> LoadFromXml(const XmlNode& node, const UIKeyedTablesSchema& schema, FunctionRef<bool(PoolString, StringView, const XmlNode&, Vector<String>&)> loadEntry,
                                   FunctionRef<void(PoolString)> setDefault) {
            Vector<String> problems;
            if (!node) {
                return problems;
            }

            for (const XmlNode child : node.Children()) {
                const StringView name = child.Name();
                if (name.empty()) {
                    continue;  // a comment or text
                }
                if (!schema.ignored.empty() && name == schema.ignored) {
                    continue;
                }
                if (name != schema.table) {
                    problems.push_back(schema.unknownElement(name));
                    continue;
                }
                const auto id = child.GetAttribute("id");
                if (!id || id->empty()) {
                    problems.push_back(String(schema.missingId.data(), schema.missingId.size()));
                    continue;
                }
                const PoolString table = PoolString::Intern(*id);
                size_t loaded = 0;
                for (const XmlNode entry : child.Children()) {
                    const StringView entryName = entry.Name();
                    if (entryName.empty()) {
                        continue;
                    }
                    if (entryName != schema.entry) {
                        problems.push_back(Format("{} '{}': unknown element '{}'", schema.table, *id, entryName));
                        continue;
                    }
                    if (loadEntry(table, *id, entry, problems)) {
                        ++loaded;
                    }
                }
                if (loaded == 0 && !Has(table)) {
                    problems.push_back(Format("{} '{}' has no {}", schema.table, *id, schema.entries));
                }
            }

            if (const auto defaultId = node.GetAttribute("default")) {
                const PoolString defaultTable = PoolString::Intern(*defaultId);
                if (Has(defaultTable)) {
                    setDefault(defaultTable);
                } else {
                    problems.push_back(Format("the default {} '{}' has no {}", schema.table, *defaultId, schema.entries));
                }
            }
            // The messages repeat ids, keys and values of the file
            for (String& problem : problems) {
                problem = UIText::TidyMessage(StringView(problem));
            }
            return problems;
        }

    private:
        [[nodiscard]] const Table* FindTable(PoolString id) const {
            for (const Table& table : _tables) {
                if (table.id == id) {
                    return &table;
                }
            }
            return nullptr;
        }

        [[nodiscard]] static const TValue* FindIn(const Table* table, PoolString key) {
            if (!table) {
                return nullptr;
            }
            const auto it = table->values.find(key);
            return it == table->values.end() ? nullptr : &it->second;
        }

        Vector<Table> _tables;
        Vector<PoolString> _ids;
        PoolString _default;
        PoolString _current;
        uint64_t _version;
    };

}  // namespace BECore
