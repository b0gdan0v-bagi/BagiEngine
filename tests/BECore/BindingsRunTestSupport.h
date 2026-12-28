#pragma once

#include <BECore/Bindings/BindingRunner.h>
#include <BECore/Bindings/BindingsLibrary.h>
#include <BECore/BindingsTestTypes.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Types/Types.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    /// The levels of `RunRig`, by position
    inline constexpr LevelIndex kProbeLevel = 0;
    inline constexpr LevelIndex kUiLevel = 1;
    inline constexpr LevelIndex kViewLevel = 2;

    /// A host that gives what a case put at each level
    class TestBindingHost : public IBindingHost {
    public:
        TypedRef FindLevel(LevelIndex level) override {
            ++asked[level];
            return objects[level];
        }

        bool CountsEvents() const override {
            return counts;
        }

        Array<TypedRef, kMaxContextLevels> objects{};
        /// How many times each level was asked for
        Array<size_t, kMaxContextLevels> asked{};
        bool counts = true;
    };

    /// A runner over the elements @p body of a document with the levels `probe`, `ui` and `view`, an object at each
    struct RunRig {
        explicit RunRig(StringView body) {
            XmlDeserializer reader;
            const String text = Format(R"(<Bindings><context probe="BndProbe" ui="BndUi" view="BndFacts"/>{}</Bindings>)", body);
            EXPECT_TRUE(reader.LoadFromString(text)) << text.c_str();
            const auto linked = ReadBindings(reader, "run.xml");
            if (!linked.has_value()) {
                for (const String& problem : linked.error()) {
                    ADD_FAILURE() << problem.c_str();
                }
            }
            host.objects[kProbeLevel] = TypedRef::Of(probe);
            host.objects[kUiLevel] = TypedRef::Of(ui);
            host.objects[kViewLevel] = TypedRef::Of(view);
            // A refused document has failed the case above; the case goes on over a document with nothing in it
            runner = New<BindingRunner>(linked.has_value() ? *linked : IntrusivePtr<const LinkedBindings>(New<LinkedBindings>()), host);
            runner->Refresh();
        }

        // A refused document has no binding and no machine to ask about, and the case that asks must fail, not crash
        [[nodiscard]] BindingCounts Counts(size_t binding) const {
            return runner && binding < runner->Bindings().bindings.size() ? runner->Counts(binding) : BindingCounts{};
        }

        [[nodiscard]] BindingMachineStatus Machine(size_t machine = 0) const {
            return runner && machine < runner->Bindings().machines.size() ? runner->MachineStatus(machine) : BindingMachineStatus{};
        }

        BindingsData::BndProbe probe;
        BindingsData::BndUi ui;
        BindingsData::BndFacts view;
        TestBindingHost host;
        /// Declared last, so it goes before what it calls
        IntrusivePtr<BindingRunner> runner;
    };

}  // namespace BECore::Tests
