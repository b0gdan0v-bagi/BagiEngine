#include "SheetPanelSlots.h"

#include <BECore/Values/Sheet/SheetEquations.h>
#include <BECore/Values/Sheet/SheetLibrary.h>
#include <EASTL/algorithm.h>
#include <Widgets/ImGuiTheme.h>
#include <Widgets/SheetPanel/SheetPanelModel.h>
#include <cfloat>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr StringView kSlotName = "sheetEquations";

        constexpr float kSegmentGapEm = 0.6f;
        constexpr float kLineGapEm = 0.35f;
        constexpr float kRowGapEm = 0.8f;
        /// The formulas of a row stand in from its title
        constexpr float kIndentEm = 1.0f;
        /// The height of the region; a taller sheet scrolls in it
        constexpr float kMaxHeightEm = 22.0f;

        NotationTextSize Measure(StringView text, float size) {
            ImFont* const font = ImGui::GetFont();
            const ImFontBaked* const baked = font->GetFontBaked(size);
            const ImVec2 box = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.data(), text.data() + text.size());
            return {box.x, baked->Ascent, -baked->Descent};
        }

        ImU32 ColourOf(SheetPanelLineColour colour) {
            switch (colour) {
                case SheetPanelLineColour::Title:
                    return ImGui::GetColorU32(ImGuiCol_TextDisabled);
                case SheetPanelLineColour::Broken:
                case SheetPanelLineColour::Error:
                    return ImGui::GetColorU32(GetImGuiPalette().error);
                case SheetPanelLineColour::Text:
                    break;
            }
            return ImGui::GetColorU32(ImGuiCol_Text);
        }

        NotationNode Equals(const NotationNode& left, const NotationNode& right) {
            return MakeRow({left, MakeSign(NotationSign::Equal), right});
        }

    }  // namespace

    void SheetPanelSlots::Register() {
        _equationsSlot = PanelSlots::GetInstance().Register(kSlotName, [this] { Draw(); });
    }

    void SheetPanelSlots::AddFormula(Line& line, const NotationNode& node) const {
        Segment& segment = line.segments.emplace_back();
        segment.formula = LayoutNotation(node, _fontSize, Measure);
        segment.width = segment.formula->width;
    }

    void SheetPanelSlots::AddText(Line& line, String text) const {
        Segment& segment = line.segments.emplace_back();
        segment.width = Measure(text, _fontSize).width;
        segment.text = std::move(text);
    }

    void SheetPanelSlots::Finish(Block& block, Line line) {
        const NotationTextSize plain = Measure("x", _fontSize);
        line.ascent = plain.ascent;
        float descent = plain.descent;
        float width = kIndentEm * _fontSize;
        for (const Segment& segment : line.segments) {
            if (segment.formula) {
                line.ascent = eastl::max(line.ascent, segment.formula->ascent);
                descent = eastl::max(descent, segment.formula->descent);
            }
            width += segment.width + kSegmentGapEm * _fontSize;
        }
        line.height = line.ascent + descent + kLineGapEm * _fontSize;
        block.height += line.height;
        _width = eastl::max(_width, width);
        block.lines.push_back(std::move(line));
    }

    void SheetPanelSlots::Build(float fontSize) {
        _fontSize = fontSize;
        _builtRevision = _model.GetRevision();
        _blocks.clear();
        _width = 0.0f;
        _height = 0.0f;

        const LoadedSheet* const sheet = _model.GetChosenSheet();
        if (sheet == nullptr) {
            return;
        }
        const Span<const SheetRow> rows(sheet->rows.data(), sheet->rows.size());
        const Vector<SheetEquation> equations = BuildSheetEquations(sheet->document, rows);
        const size_t inputs = sheet->document.inputs.size();

        for (size_t i = 0; i < equations.size(); ++i) {
            const SheetEquation& equation = equations[i];
            const bool isInput = i < inputs;
            const String& name = isInput ? sheet->document.inputs[i].name : sheet->document.formulas[i - inputs].name;
            const String& title = isInput ? sheet->document.inputs[i].title : sheet->document.formulas[i - inputs].title;
            Block& block = _blocks.emplace_back();

            Line heading;
            heading.colour = SheetPanelLineColour::Title;
            AddText(heading, title.empty() ? name : title);
            Finish(block, std::move(heading));

            const auto formulaLine = [this, &block](const NotationNode& node) {
                Line line;
                AddFormula(line, node);
                Finish(block, std::move(line));
            };
            if (equation.equation) {
                formulaLine(*equation.equation);
                if (equation.numbers) {
                    formulaLine(MakeRow({MakeSign(NotationSign::Equal), *equation.numbers}));
                }
                if (equation.value) {
                    formulaLine(MakeRow({MakeSign(NotationSign::Equal), *equation.value}));
                }
            } else {
                if (!isInput) {
                    Line written;
                    AddText(written, Format("{} = {}", name, sheet->document.formulas[i - inputs].expr));
                    Finish(block, std::move(written));
                }
                if (equation.value) {
                    formulaLine(Equals(equation.symbol, *equation.value));
                } else if (isInput) {
                    formulaLine(equation.symbol);
                }
            }

            for (const Optional<SheetLimitEquation>* limit : {&equation.min, &equation.max}) {
                if (!*limit) {
                    continue;
                }
                Line line;
                line.colour = (*limit)->ok ? SheetPanelLineColour::Text : SheetPanelLineColour::Broken;
                AddFormula(line, (*limit)->relation);
                AddText(line, "margin");
                AddFormula(line, (*limit)->margin);
                if ((*limit)->factor) {
                    AddText(line, "factor");
                    AddFormula(line, *(*limit)->factor);
                }
                Finish(block, std::move(line));
            }

            for (const SheetError& error : sheet->errors) {
                if (error.row == static_cast<int32_t>(i)) {
                    Line line;
                    line.colour = SheetPanelLineColour::Error;
                    AddText(line, error.text);
                    Finish(block, std::move(line));
                }
            }

            block.top = _height;
            _height += block.height + kRowGapEm * _fontSize;
        }
    }

    void SheetPanelSlots::DrawLine(const Line& line, float x, float y) {
        ImDrawList* const draw = ImGui::GetWindowDrawList();
        ImFont* const font = ImGui::GetFont();
        const ImU32 colour = ColourOf(line.colour);
        const float baseline = y + line.ascent;
        const float plainAscent = Measure("x", _fontSize).ascent;
        for (const Segment& segment : line.segments) {
            if (segment.formula) {
                for (const NotationText& text : segment.formula->texts) {
                    const ImVec2 position(x + text.position.x, baseline + text.position.y - Measure(text.text, text.size).ascent);
                    draw->AddText(font, text.size, position, colour, text.text.data(), text.text.data() + text.text.size());
                    ++_drawnTexts;
                }
                for (const NotationStroke& stroke : segment.formula->strokes) {
                    FixedVector<ImVec2, NotationStroke::kMaxPoints> points;
                    for (const Vec2& point : stroke.points) {
                        points.push_back(ImVec2(x + point.x, baseline + point.y));
                    }
                    draw->AddPolyline(points.data(), static_cast<int>(points.size()), colour, ImDrawFlags_None, stroke.thickness);
                }
            } else {
                // An item, so that the text can be found and copied as any other
                ImGui::SetCursorScreenPos(ImVec2(x, baseline - plainAscent));
                ImGui::PushStyleColor(ImGuiCol_Text, colour);
                ImGui::TextUnformatted(segment.text.data(), segment.text.data() + segment.text.size());
                ImGui::PopStyleColor();
            }
            x += segment.width + kSegmentGapEm * _fontSize;
        }
        _drawnErrors += line.colour == SheetPanelLineColour::Error ? 1 : 0;
    }

    void SheetPanelSlots::Draw() {
        const float fontSize = ImGui::GetFontSize();
        if (_builtRevision != _model.GetRevision() || _fontSize != fontSize) {
            Build(fontSize);
        }
        _drawnRows = 0;
        _drawnTexts = 0;
        _drawnErrors = 0;
        if (_blocks.empty()) {
            return;
        }

        const float height = eastl::min(_height + ImGui::GetStyle().ScrollbarSize, kMaxHeightEm * fontSize);
        if (ImGui::BeginChild("##sheetEquations", ImVec2(0.0f, height), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
            const ImVec2 start = ImGui::GetCursorPos();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            // The extent of the whole sheet, so that the scrollbars cover the rows that are not submitted
            ImGui::Dummy(ImVec2(_width, _height));
            const float viewTop = ImGui::GetScrollY();
            const float viewBottom = viewTop + ImGui::GetWindowHeight();
            for (const Block& block : _blocks) {
                if (start.y + block.top > viewBottom || start.y + block.top + block.height < viewTop) {
                    continue;
                }
                float y = origin.y + block.top;
                for (const Line& line : block.lines) {
                    DrawLine(line, origin.x + (line.colour == SheetPanelLineColour::Title ? 0.0f : kIndentEm * fontSize), y);
                    y += line.height;
                }
                ++_drawnRows;
            }
        }
        ImGui::EndChild();
    }

}  // namespace BECore
