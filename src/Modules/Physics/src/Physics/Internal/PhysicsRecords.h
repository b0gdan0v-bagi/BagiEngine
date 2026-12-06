#pragma once

#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <EASTL/sort.h>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace BECore {

    /**
     * @brief The records a physics world keeps for the components of one kind, in the order they registered
     *
     * The component holds the index of its record. A record that left stays as a hole (its component null) until Compact(), so a removal moves nothing.
     */
    template <typename Record>
    class PhysicsRecords {
    public:
        using Component = std::remove_pointer_t<decltype(Record::component)>;

        void Add(Component& component) {
            // A scene that is never stepped is never compacted by a step
            if (_holes > _records.size() / 2) {
                Compact();
            }
            component._physicsRecord = static_cast<uint32_t>(_records.size());
            _records.push_back(Record{&component});
        }

        void Remove(const Component& component) {
            _records[component._physicsRecord] = Record{};
            ++_holes;
        }

        /// The record of @p component, which is registered here
        [[nodiscard]] Record& Get(const Component& component) {
            return _records[component._physicsRecord];
        }
        [[nodiscard]] const Record& Get(const Component& component) const {
            return _records[component._physicsRecord];
        }

        /// Closes the holes; the order stays
        void Compact() {
            if (_holes == 0) {
                return;
            }
            size_t kept = 0;
            for (const Record& record : _records) {
                if (record.component != nullptr) {
                    _records[kept++] = record;
                }
            }
            _records.resize(kept);
            _holes = 0;
            WriteIndices();
        }

        /// Orders the records, which have no holes, by the number @p order gives each component
        void Sort(const HashMap<const IComponent*, uint32_t>& order) {
            eastl::sort(_records.begin(), _records.end(), [&order](const Record& left, const Record& right) { return order.find(left.component)->second < order.find(right.component)->second; });
            WriteIndices();
        }

        /// The records, the holes among them
        [[nodiscard]] Vector<Record>& GetAll() {
            return _records;
        }
        [[nodiscard]] const Vector<Record>& GetAll() const {
            return _records;
        }

    private:
        void WriteIndices() {
            for (size_t i = 0; i < _records.size(); ++i) {
                _records[i].component->_physicsRecord = static_cast<uint32_t>(i);
            }
        }

        Vector<Record> _records;
        size_t _holes = 0;
    };

}  // namespace BECore
