#include "UITextFieldComponent.h"

#include <BECore/Clipboard/Clipboard.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/Text/Utf8.h>
#include <BECore/Time/FrameDemand.h>
#include <BECore/Time/Time.h>
#include <BECore/UI/UIElement.h>
#include <BECore/UI/UIListItemScope.h>
#include <BECore/UI/UIThemes.h>
#include <BECore/UI/UIVars.h>
#include <Generated/UITextFieldComponent.gen.hpp>
#include <cmath>

namespace BECore {

    namespace {

        constexpr float kFitTolerance = 0.01f;  // canvas units: the rounding of a line height must not fail a field made as high as its line
        constexpr float kLineSlack = 1.0f;      // canvas units added to the width of the line handed to the painter, so rounding never makes it clip

        int PixelSize(float fontSize, float scale) {
            return FontAtlasLibrary::QuantizeSize(UITextPainter::EffectiveFontSize(fontSize) * scale);
        }

        float LineHeight(const Font& font, int pixelSize, float scale) {
            return font.GetVerticalMetrics(static_cast<float>(pixelSize)).LineHeight() / scale;
        }

        Color Fade(const Color& color, bool disabled) {
            return disabled ? WithAlpha(color, kDisabledAlpha) : color;
        }

    }  // namespace

    Rect UITextFieldComponent::TextArea(const Rect& rect) {
        return {rect.x + kPadding, rect.y, std::max(0.0f, rect.w - 2.0f * kPadding), rect.h};
    }

    UITextParams UITextFieldComponent::MakeParams(float fontSize, StringView text) const {
        UITextParams params;
        params.text = text;
        params.font = font;
        params.fontFamily = fontFamily;
        params.fontWeight = fontWeight;
        params.fontSize = fontSize;
        params.verticalAlign = UIVerticalAlign::Center;
        params.overflow = TextOverflow::Clip;
        params.wrap = false;
        return params;
    }

    StringView UITextFieldComponent::GetValue() const {
        return bind.Empty() ? _edit.GetText() : CoreManager::GetUIVars().Get(bind);
    }

    const UITextEdit& UITextFieldComponent::GetEdit() const {
        Sync();
        return _edit;
    }

    StringView UITextFieldComponent::GetShownPlaceholder() const {
        return _painter.GetDisplayText(StringView(placeholder));
    }

    void UITextFieldComponent::Sync() const {
        if (bind.Empty()) {
            return;
        }
        const UIVars& variables = CoreManager::GetUIVars();
        if (bind == _seenBind && variables.GetVersion() == _seenVersion) {
            return;
        }
        _seenBind = bind;
        _seenVersion = variables.GetVersion();
        _edit.SetText(variables.Get(bind));
    }

    void UITextFieldComponent::PrepareEdit() {
        Sync();
        _edit.SetLimit(maxLength);
        _edit.SetFilter(filter, StringView(allowed));
    }

    void UITextFieldComponent::WriteValue() {
        if (bind.Empty()) {
            return;
        }
        UIVars& variables = CoreManager::GetUIVars();
        variables.Set(bind, _edit.GetText());
        _seenVersion = variables.GetVersion();
    }

    void UITextFieldComponent::SetValue(StringView value) {
        _seenBind = bind;  // Sync() would take the value written here for a change of the app
        _edit.SetText(value);
        WriteValue();
    }

    void UITextFieldComponent::SelectAll() {
        Sync();
        _edit.SelectAll();
    }

    void UITextFieldComponent::BeginEdit(const UIElement& owner, float canvasX) {
        _edited = true;
        SetCaretAt(owner, canvasX, false);
        _blinkStart = CoreManager::GetTime().GetTotalTime();
        _blinkVersion = _edit.GetVersion();
    }

    void UITextFieldComponent::SetCaretAt(const UIElement& owner, float canvasX, bool extend) {
        PrepareEdit();
        const TextFonts& fonts = _painter.ResolveFonts(MakeParams(owner.active.fontSize, {}));
        if (fonts.GetChain().Empty()) {
            return;
        }
        MeasureLine(fonts, PixelSize(owner.active.fontSize, _scale));
        size_t offset = NearestOffset((canvasX - TextArea(owner.rect).x) * _scale + _scroll);
        if (IsComposing()) {
            // The shown line holds the composition where the value holds the selection
            const size_t begin = _edit.GetSelectionBegin();
            const size_t composed = _edit.GetComposition().size();
            if (offset > begin + composed) {
                offset = offset - composed + (_edit.GetSelectionEnd() - begin);
            } else if (offset > begin) {
                offset = begin;
            }
        }
        _edit.SetCaret(offset, extend);
    }

    void UITextFieldComponent::Insert(StringView text) {
        PrepareEdit();
        if (_edit.Insert(text)) {
            WriteValue();
        }
    }

    void UITextFieldComponent::SetComposition(StringView text) {
        Sync();
        _edit.SetComposition(text);
    }

    bool UITextFieldComponent::CopySelection() const {
        return _edit.HasSelection() && CoreManager::GetClipboard().SetText(_edit.GetSelectedText());
    }

    void UITextFieldComponent::HandleKey(SDL_Keycode key, SDL_Keymod mod) {
        PrepareEdit();
        if (IsComposing()) {
            return;
        }
        const bool extend = (mod & SDL_KMOD_SHIFT) != 0;
        const bool shortcut = (mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0 && (mod & SDL_KMOD_ALT) == 0;
        bool changed = false;
        switch (key) {
            case SDLK_BACKSPACE:
                changed = _edit.Backspace();
                break;
            case SDLK_DELETE:
                changed = _edit.Delete();
                break;
            case SDLK_LEFT:
                _edit.MoveLeft(extend);
                break;
            case SDLK_RIGHT:
                _edit.MoveRight(extend);
                break;
            case SDLK_HOME:
                _edit.MoveHome(extend);
                break;
            case SDLK_END:
                _edit.MoveEnd(extend);
                break;
            case SDLK_A:
                if (shortcut) {
                    _edit.SelectAll();
                }
                break;
            case SDLK_C:
                if (shortcut) {
                    CopySelection();
                }
                break;
            case SDLK_X:
                // What the clipboard did not take stays in the field
                changed = shortcut && CopySelection() && _edit.DeleteSelection();
                break;
            default:
                break;
        }
        if (changed) {
            WriteValue();
        }
    }

    void UITextFieldComponent::EndEdit() {
        _edited = false;
        _edit.SetComposition({});
        _scroll = 0.0f;
    }

    void UITextFieldComponent::OnRecycled(UIElement& /*owner*/) {
        EndEdit();
        _edit.SetText({});  // the line of a field with no variable is of the item it was typed in
        _seenBind = {};     // and that of a bound one is read again
        _textBlend.Reset();
    }

    void UITextFieldComponent::MeasureLine(const TextFonts& fonts, int pixelSize) {
        if (_stopsFontLoad == fonts.GetLoadCount() && _stopsPixelSize == pixelSize && _stopsVersion == _edit.GetVersion()) {
            return;
        }
        _stopsFontLoad = fonts.GetLoadCount();
        _stopsPixelSize = pixelSize;
        _stopsVersion = _edit.GetVersion();

        const StringView value = _edit.GetText();
        const StringView composition = _edit.GetComposition();
        _line.clear();
        if (composition.empty()) {
            _line.append(value.data(), value.size());
        } else {
            _line.append(value.data(), _edit.GetSelectionBegin());
            _line.append(composition.data(), composition.size());
            _line.append(value.data() + _edit.GetSelectionEnd(), value.size() - _edit.GetSelectionEnd());
        }
        // The game may set a value with line breaks or tabs; byte for byte, so the offsets stay those of the value
        for (char& byte : _line) {
            if (byte == '\n' || byte == '\r' || byte == '\t') {
                byte = ' ';
            }
        }

        // The pen positions TextLayout gives the glyphs of one line: each from the font of the chain that has it (a space from the primary), its advance,
        // and the kerning of each pair of one font
        const FontChain& chain = fonts.GetChain();
        const float size = static_cast<float>(pixelSize);
        _stops.clear();
        float x = 0.0f;
        FontChain::Glyph previous;
        for (size_t pos = 0; pos < _line.size();) {
            const size_t start = pos;
            const char32_t codePoint = Utf8::DecodeNext(StringView(_line), pos);
            const FontChain::Glyph glyph = codePoint == U' ' ? FontChain::Glyph{0, chain.Primary().ResolveGlyph(U' ')} : chain.Resolve(codePoint);
            const Font& own = chain.GetFont(glyph.font);
            if (start > 0 && previous.font == glyph.font) {
                x += own.GetKerning(previous.glyph, glyph.glyph, size);
            }
            _stops.push_back({start, x});
            x += own.GetAdvance(glyph.glyph, size);
            previous = glyph;
        }
        _stops.push_back({_line.size(), x});
    }

    float UITextFieldComponent::StopX(size_t offset) const {
        for (const CaretStop& stop : _stops) {
            if (stop.offset >= offset) {
                return stop.x;
            }
        }
        return _stops.empty() ? 0.0f : _stops.back().x;
    }

    size_t UITextFieldComponent::NearestOffset(float x) const {
        size_t nearest = 0;
        float distance = std::numeric_limits<float>::max();
        for (const CaretStop& stop : _stops) {
            if (std::abs(stop.x - x) < distance) {
                distance = std::abs(stop.x - x);
                nearest = stop.offset;
            }
        }
        return nearest;
    }

    size_t UITextFieldComponent::ShownCaret() const {
        return IsComposing() ? _edit.GetSelectionBegin() + _edit.GetComposition().size() : _edit.GetCaret();
    }

    void UITextFieldComponent::FollowCaret(float visible) {
        if (!_edited) {
            _scroll = 0.0f;
            return;
        }
        const float caretWidth = kCaretWidth * _scale;
        const float caret = StopX(ShownCaret());
        _scroll = std::max(std::min(_scroll, caret), caret + caretWidth - visible);
        // A line that got shorter comes back into view
        _scroll = std::clamp(_scroll, 0.0f, std::max(0.0f, _stops.back().x + caretWidth - visible));
    }

    void UITextFieldComponent::DrawCaret(IRenderer& renderer, float x, float y, float height, const Color& text) {
        const double now = CoreManager::GetTime().GetTotalTime();
        if (_blinkVersion != _edit.GetVersion()) {
            _blinkVersion = _edit.GetVersion();
            _blinkStart = now;
        }
        const double phase = std::floor((now - _blinkStart) / kCaretBlink);
        if (std::fmod(phase, 2.0) == 0.0) {
            renderer.DrawFilledRect(x, y, kCaretWidth, height, caretColor.a > 0 ? Color(caretColor) : text);
        }
        CoreManager::GetFrameDemand().WakeAtGameTime(_blinkStart + (phase + 1.0) * kCaretBlink);
    }

    void UITextFieldComponent::DrawSelf(IRenderer& renderer, UIElement& owner) {
        const float scale = renderer.GetViewTransform().RestScale();
        if (owner.rect.IsEmpty() || scale <= 0.0f) {
            return;
        }
        Sync();
        _scale = scale;
        const Color base = owner.activePaint.textColor.value_or(textColor);
        const Color text = owner.IsRepaintable() ? owner.FollowState(_textBlend, base) : base;
        if (_edited) {
            const Color caret = caretColor.a > 0 ? Color(caretColor) : text;
            owner.DrawFrame(renderer, focusColor.a > 0 ? Color(focusColor) : WithAlpha(caret, kFocusFrameAlpha), kFocusFrameWidth);
        }
        const Rect area = TextArea(owner.rect);
        const float fontSize = owner.active.fontSize;
        const TextFonts* fonts = area.IsEmpty() ? nullptr : &_painter.ResolveFonts(MakeParams(fontSize, {}));
        if (!fonts || fonts->GetChain().Empty()) {
            return;
        }
        const int pixelSize = PixelSize(fontSize, scale);
        MeasureLine(*fonts, pixelSize);
        FollowCaret(area.w * scale);

        // The line the painter centres in the height of the rect: the selection, the underline and the caret are as high
        const float lineHeight = LineHeight(fonts->GetChain().Primary(), pixelSize, scale);
        const float lineTop = area.y + std::max(0.0f, area.h - lineHeight) * 0.5f;
        const float textX = area.x - _scroll / scale;
        const auto xOf = [&](size_t offset) { return textX + StopX(offset) / scale; };

        renderer.PushClipRect(renderer.GetViewTransform().ToOutput(area.x, area.y, area.w, area.h));
        if (_edited && !IsComposing() && _edit.HasSelection()) {
            const float begin = xOf(_edit.GetSelectionBegin());
            renderer.DrawFilledRect(begin, lineTop, xOf(_edit.GetSelectionEnd()) - begin, lineHeight, selectionColor.a > 0 ? Color(selectionColor) : kSelectionFallback);
        }
        const bool disabled = owner.IsDisabled();
        if (_line.empty()) {
            const Color color = placeholderColor.a > 0 ? Color(placeholderColor) : WithAlpha(text, kPlaceholderAlpha);
            _painter.Draw(renderer, MakeParams(fontSize, StringView(placeholder)), area, Fade(color, disabled), color);
        } else {
            UITextParams params = MakeParams(fontSize, StringView(_line));
            params.literal = true;
            _painter.Draw(renderer, params, Rect(textX, area.y, _stops.back().x / scale + kLineSlack, area.h), Fade(text, disabled), text);
        }
        if (IsComposing()) {
            const float begin = xOf(_edit.GetSelectionBegin());
            renderer.DrawFilledRect(begin, lineTop + lineHeight - kUnderlineHeight, xOf(ShownCaret()) - begin, kUnderlineHeight, text);
        }
        if (_edited) {
            DrawCaret(renderer, xOf(ShownCaret()), lineTop, lineHeight, text);
        }
        renderer.PopClipRect();
    }

    UIContentFit UITextFieldComponent::CheckContent(const UIElement& owner, float width, float height, float scale) const {
        UIContentFit fit;
        const float fontSize = owner.active.fontSize;
        Font* resolved = scale > 0.0f ? _painter.ResolveFont(MakeParams(fontSize, {})) : nullptr;
        if (!resolved) {
            return fit;
        }
        fit.hasContent = true;
        if (LineHeight(*resolved, PixelSize(fontSize, scale), scale) > height + kFitTolerance) {
            fit.fits = false;
        } else if (GetValue().empty() && !placeholder.empty()) {
            fit.fits = _painter.Measure(MakeParams(fontSize, StringView(placeholder)), width, scale).x <= width - 2.0f * kPadding + kFitTolerance;
            fit.canShrink = true;
        }
        return fit;
    }

    bool UITextFieldComponent::MakesInteractive() const {
        return true;
    }

    bool UITextFieldComponent::ClaimsDrag(const UIElement& /*owner*/, bool horizontal) const {
        return horizontal && _edited;
    }

    void UITextFieldComponent::ApplyTheme(UIThemes& themes) {
        themes.Resolve(textColor);
        themes.Resolve(placeholderColor);
        themes.Resolve(selectionColor);
        themes.Resolve(caretColor);
        themes.Resolve(focusColor);
    }

    void UITextFieldComponent::BindItemTokens(const UIComponent& from, const UIListItemScope& scope) {
        if (const auto* part = from.Cast<UITextFieldComponent>()) {
            scope.BindName(part->bind, bind);
            scope.BindIndex(part->action, action);
            scope.BindText(part->placeholder, placeholder);
        }
    }

}  // namespace BECore
