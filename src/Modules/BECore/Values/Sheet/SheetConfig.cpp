#include <BECore/Cook/EditableConfigs.h>
#include <BECore/Values/Sheet/SheetData.h>
#include <BECore/Values/Sheet/SheetEvaluate.h>
#include <BECore/Widgets/ContentDocuments.h>

namespace BECore {

    namespace {

        /// What a save of an edited sheet must pass: the computation the runtime does at load
        Vector<String> CheckSheetDocument(const SheetDocument& document) {
            Vector<String> problems;
            if (auto computed = EvaluateSheet(document); !computed.has_value()) {
                for (SheetError& error : computed.error()) {
                    problems.push_back(std::move(error.text));
                }
            }
            return problems;
        }

        constexpr StringView kNewSheetText = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Sheet>\n  <inputs/>\n  <formulas/>\n</Sheet>\n";

        // No cooker claims a sheet, so it stays XML in a package and the library reads what a person edits
        const EditableConfig<SheetDocument> kSheetConfig{
            {.rootElement = kSheetElement, .listElements = {{"inputs", "input"}, {"formulas", "formula"}}, .createWord = NewContentWords::kSheet, .newText = kNewSheetText, .newStem = "Calculation"}};
        const ConfigCheck<SheetDocument> kSheetCheck{&CheckSheetDocument};

    }  // namespace

}  // namespace BECore
