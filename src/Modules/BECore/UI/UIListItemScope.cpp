#include "UIListItemScope.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Memory/ArenaAllocator.h>
#include <BECore/Memory/ScratchArena.h>
#include <BECore/UI/UIVars.h>

namespace BECore {

    namespace {

        constexpr StringView kIndexToken = "$index";
        constexpr StringView kTextIndexToken = "{$index}";
        constexpr StringView kTextDataToken = "{.";

        template <typename TString>
        void Append(TString& out, StringView text) {
            out.append(text.data(), text.size());
        }

        template <typename TString>
        void AppendNumber(TString& out, uint32_t number) {
            FormatTo(eastl::back_inserter(out), "{}", number);
        }

        /// What stands for `$index`: the node of a tree, else the number
        template <typename TString>
        void AppendId(TString& out, PoolString node, uint32_t index) {
            if (node.Empty()) {
                AppendNumber(out, index);
            } else {
                Append(out, node.ToStringView());
            }
        }

        /// `<bind>.<index>`
        template <typename TString>
        void AppendItem(TString& out, PoolString bind, PoolString node, uint32_t index) {
            Append(out, bind.ToStringView());
            out += '.';
            AppendId(out, node, index);
        }

        StringView View(const ArenaString& text) {
            return {text.data(), text.size()};
        }

    }  // namespace

    void UIListItemScope::BindText(const String& from, String& out) const {
        const StringView text(from);
        const bool hasData = !_bind.Empty() && text.find(kTextDataToken) != StringView::npos;
        if (!hasData && text.find(kTextIndexToken) == StringView::npos) {
            return;
        }
        out.clear();
        for (size_t i = 0; i < text.size();) {
            const StringView rest = text.substr(i);
            if (rest.starts_with("{{")) {
                Append(out, rest.substr(0, 2));  // a literal brace starts no token
                i += 2;
            } else if (!_bind.Empty() && rest.starts_with(kTextDataToken)) {
                out += '{';
                AppendItem(out, _bind, _node, _index);
                ++i;  // `.x}` follows as written
            } else if (rest.starts_with(kTextIndexToken)) {
                AppendId(out, _node, _index);
                i += kTextIndexToken.size();
            } else {
                out += text[i++];
            }
        }
    }

    void UIListItemScope::BindName(PoolString from, PoolString& out) const {
        const StringView field = from.ToStringView();
        if (_bind.Empty() || !field.starts_with('.')) {
            return;
        }
        out = InternForAll(from, [this, field](uint32_t index, ArenaString& name) {
            AppendItem(name, _bind, _node, index);
            Append(name, field);
        });
    }

    void UIListItemScope::BindIndex(PoolString from, PoolString& out) const {
        const StringView field = from.ToStringView();
        if (field.find(kIndexToken) == StringView::npos) {
            return;
        }
        out = InternForAll(from, [this, field](uint32_t index, ArenaString& name) {
            size_t copied = 0;
            for (size_t token = field.find(kIndexToken); token != StringView::npos; token = field.find(kIndexToken, copied)) {
                Append(name, field.substr(copied, token - copied));
                AppendId(name, _node, index);
                copied = token + kIndexToken.size();
            }
            Append(name, field.substr(copied));
        });
    }

    void UIListItemScope::BindData(PoolString from, PoolString& out) const {
        const StringView field = from.ToStringView();
        if (_bind.Empty() || !IsDataToken(from)) {
            return;
        }
        const ScratchScope scratch;
        ArenaString name;
        AppendItem(name, _bind, _node, _index);
        Append(name, field.substr(1, field.size() - 2));
        // Find: a variable nobody set has no name yet, and the refresh after its `Set` finds it
        const Optional<PoolString> known = PoolString::Find(View(name));
        out = PoolString::Intern(known ? CoreManager::GetUIVars().Get(*known) : StringView{});
    }

    bool UIListItemScope::IsDataToken(PoolString name) {
        const StringView text = name.ToStringView();
        return text.starts_with(kTextDataToken) && text.ends_with('}');
    }

    PoolString UIListItemScope::InternForAll(PoolString field, FunctionRef<void(uint32_t, ArenaString&)> compose) const {
        const ScratchScope scratch;
        ArenaString name;
        if (_interned) {
            for (uint32_t& done = (*_interned)[field]; done < _count; ++done) {
                name.clear();
                compose(done, name);
                [[maybe_unused]] const PoolString interned = PoolString::Intern(View(name));
            }
        }
        name.clear();
        compose(_index, name);
        return PoolString::Intern(View(name));
    }

}  // namespace BECore
