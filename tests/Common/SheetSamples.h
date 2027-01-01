#pragma once

#include <BECore/PoolString/PoolString.h>
#include <BECore/Types/Types.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <gtest/gtest.h>

namespace BECore::Tests {

    inline SheetInput SheetInputOf(StringView name, double value, StringView unit = {}) {
        SheetInput input;
        input.name = String(name);
        input.value = value;
        input.unit = String(unit);
        return input;
    }

    inline SheetFormula SheetFormulaOf(StringView name, StringView expr, StringView unit = {}) {
        SheetFormula formula;
        formula.name = String(name);
        formula.expr = String(expr);
        formula.unit = String(unit);
        return formula;
    }

    /// The screw of a press: the torque that gives the force, with symbols and a limit
    inline SheetDocument ScrewSheet(double force) {
        SheetDocument sheet;
        sheet.inputs = {SheetInputOf("force", force, "kN"), SheetInputOf("d", 10.5, "mm"), SheetInputOf("lead", 3, "mm"), SheetInputOf("mu", 0.12), SheetInputOf("halfAngle", 15, "deg")};
        sheet.inputs[0].symbol = "F";
        sheet.inputs[0].title = "Force on the screw";
        sheet.inputs[4].symbol = "alpha";
        SheetFormula torque = SheetFormulaOf("torque", "force * d / 2 * tan(atan(lead / (pi * d)) + atan(mu / cos(halfAngle)))", "N*m");
        torque.symbol = "M";
        torque.title = "Torque on the screw";
        torque.max = "11";
        sheet.formulas = {torque};
        return sheet;
    }

    /// @p document as the library holds a sheet without errors
    inline LoadedSheet ComputedSheet(PoolString name, SheetDocument document) {
        LoadedSheet sheet{.name = name};
        if (auto computed = EvaluateSheet(document)) {
            sheet.rows = std::move(*computed);
        } else {
            for (const SheetError& error : computed.error()) {
                ADD_FAILURE() << error.text.c_str();
            }
        }
        sheet.document = std::move(document);
        return sheet;
    }

}  // namespace BECore::Tests
