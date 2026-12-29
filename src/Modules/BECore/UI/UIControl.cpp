#include "UIControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlService.h>
#include <BECore/UI/UIControlInput.h>
#include <BECore/UI/UIControlTree.h>

namespace BECore {

    void RegisterUIControl(ControlService& service) {
        service.RegisterHandler("ui_tree", HandleUITree);
        service.RegisterHandler("ui_click", [&service](ControlCall& call) { HandleUIClick(call, service); });
        service.RegisterHandler("ui_type", [&service](ControlCall& call) { HandleUIType(call, service); });
        service.RegisterHandler("ui_back", HandleUIBack);

        service.DescribeMethod("ui_tree", {"The canvases and elements of the active scene with their rects and the validator's findings", {}, /*quiet=*/true});
        service.DescribeMethod("ui_click", {"Clicks a visible button, toggle or slider by its name as a person would",
                                            {{"name", "string", true, "The name of the element"},
                                             {"canvas", "string", false, "The scene node of the canvas, when the name is not unique"},
                                             {"index", "integer", false, "Looks for the name inside this item of a list"},
                                             {"at", "number", false, "The horizontal position inside the element, 0 to 1; sets a slider"},
                                             {"node", "string", false, "The key of a node of the tree view called name: brings its row into view and clicks it"},
                                             {"expand", "boolean", false, "With node: expands or collapses it, presses nothing"},
                                             {"select", "string", false, "With node: add, remove, toggle or range, as a modified click"},
                                             {"rename", "boolean", false, "With node: starts its rename"}},
                                            /*quiet=*/false,
                                            /*movesApp=*/true});
        service.DescribeMethod(
            "ui_back", {"Presses Back as a phone does: leaves a text field, else closes the top window, else asks the app's Back handlers, then its scripts and bindings (BackEvent); never quits",
                        {},
                        /*quiet=*/false,
                        /*movesApp=*/true});
        service.DescribeMethod("ui_type", {"Types into a text field as a person would: clicks the named one, else the one that has the focus",
                                           {{"name", "string", false, "The name of the field to click first"},
                                            {"canvas", "string", false, "The scene node of the canvas, when the name is not unique"},
                                            {"index", "integer", false, "Looks for the name inside this item of a list"},
                                            {"clear", "boolean", false, "Empties the field before the text"},
                                            {"text", "string", false, "The text to type at the caret"},
                                            {"keys", "array", false, "Keys after the text: Enter, Escape, Backspace, Delete, Left, Right, Home, End, SelectAll, Shift+Left..."}},
                                           /*quiet=*/false,
                                           /*movesApp=*/true});
    }

}  // namespace BECore
