#include "ExactDecimal.h"

namespace BECore::Migrate {

    namespace {

        constexpr size_t kPrecision = 28;
        constexpr StringView kDecimalSpace = " \t\n\r\v\f";

        bool IsDigit(char c) {
            return c >= '0' && c <= '9';
        }

        /// The text Parse reads: trimmed and without the underscores
        String Cleaned(StringView text) {
            const size_t first = text.find_first_not_of(kDecimalSpace.data(), 0, kDecimalSpace.size());
            if (first == StringView::npos) {
                return {};
            }
            const size_t last = text.find_last_not_of(kDecimalSpace.data(), StringView::npos, kDecimalSpace.size());
            String out;
            for (const char c : text.substr(first, last - first + 1)) {
                if (c != '_') {
                    out.push_back(c);
                }
            }
            return out;
        }

        String WithoutLeadingZeros(const String& digits) {
            const size_t first = digits.find_first_not_of('0');
            return first == String::npos ? String("0") : String(StringView(digits).substr(first));
        }

        /// Both without leading zeros
        bool IsLessMagnitude(const String& left, const String& right) {
            return left.size() != right.size() ? left.size() < right.size() : StringView(left) < StringView(right);
        }

        /// The sum of two digit strings, or their difference when @p subtract, for which @p larger is not less than @p smaller
        String Combine(const String& larger, const String& smaller, bool subtract) {
            String reversed;
            int carry = 0;
            const size_t length = std::max(larger.size(), smaller.size());
            for (size_t i = 0; i < length || carry != 0; ++i) {
                const int left = i < larger.size() ? larger[larger.size() - 1 - i] - '0' : 0;
                const int right = i < smaller.size() ? smaller[smaller.size() - 1 - i] - '0' : 0;
                int digit = subtract ? left - right - carry : left + right + carry;
                carry = subtract ? (digit < 0 ? 1 : 0) : digit / 10;
                digit = (digit + 10) % 10;
                reversed.push_back(static_cast<char>('0' + digit));
            }
            std::reverse(reversed.begin(), reversed.end());
            return WithoutLeadingZeros(reversed);
        }

        /// Cuts @p digits to the precision, half to even, and moves what was cut into @p exponent
        void Round(String& digits, int32_t& exponent) {
            if (digits.size() <= kPrecision) {
                return;
            }
            const StringView cut = StringView(digits).substr(kPrecision);
            const bool pastHalf = cut.substr(1).find_first_not_of('0') != StringView::npos;
            const bool lastIsOdd = (digits[kPrecision - 1] - '0') % 2 != 0;
            const bool up = cut.front() > '5' || (cut.front() == '5' && (pastHalf || lastIsOdd));
            exponent += static_cast<int32_t>(cut.size());
            digits.erase(kPrecision);
            if (up) {
                digits = Combine(digits, "1", false);
                if (digits.size() > kPrecision) {
                    // All nines carried over: the digit that falls off is a zero
                    digits.pop_back();
                    ++exponent;
                }
            }
        }

    }  // namespace

    ExactDecimal::ExactDecimal(bool negative, String digits, int32_t exponent) : _digits(std::move(digits)), _exponent(exponent), _negative(negative) {}

    Optional<ExactDecimal> ExactDecimal::Parse(StringView text) {
        const String cleaned = Cleaned(text);
        if (cleaned.empty() || cleaned.size() > kMaxDecimalTextBytes) {
            return std::nullopt;
        }
        size_t at = 0;
        const auto take = [&](char c) {
            const bool found = at < cleaned.size() && cleaned[at] == c;
            at += found ? 1 : 0;
            return found;
        };
        const bool negative = take('-');
        if (!negative) {
            take('+');
        }
        String digits;
        int32_t fraction = 0;
        while (at < cleaned.size() && IsDigit(cleaned[at])) {
            digits.push_back(cleaned[at++]);
        }
        if (take('.')) {
            while (at < cleaned.size() && IsDigit(cleaned[at])) {
                digits.push_back(cleaned[at++]);
                ++fraction;
            }
        }
        if (digits.empty()) {
            return std::nullopt;
        }
        int32_t exponent = 0;
        if (take('e') || take('E')) {
            const bool below = take('-');
            if (!below) {
                take('+');
            }
            if (at == cleaned.size()) {
                return std::nullopt;
            }
            while (at < cleaned.size() && IsDigit(cleaned[at])) {
                exponent = exponent * 10 + (cleaned[at++] - '0');
                if (exponent > kMaxDecimalExponent) {
                    return std::nullopt;
                }
            }
            exponent = below ? -exponent : exponent;
        }
        if (at != cleaned.size()) {
            return std::nullopt;
        }
        return ExactDecimal(negative, WithoutLeadingZeros(digits), exponent - fraction);
    }

    ExactDecimal ExactDecimal::operator-(const ExactDecimal& other) const {
        int32_t exponent = std::min(_exponent, other._exponent);
        const auto aligned = [exponent](const ExactDecimal& number) {
            String digits = number._digits;
            if (!number.IsZero()) {
                digits.append(static_cast<size_t>(number._exponent - exponent), '0');
            }
            return digits;
        };
        const String left = aligned(*this);
        const String right = aligned(other);
        const bool leftIsLess = IsLessMagnitude(left, right);
        // Signs that differ make the magnitudes add up
        const bool subtract = _negative == other._negative;
        const bool negative = leftIsLess ? !other._negative : _negative;
        String digits = Combine(leftIsLess ? right : left, leftIsLess ? left : right, subtract);
        Round(digits, exponent);
        return ExactDecimal(negative, std::move(digits), exponent);
    }

    bool ExactDecimal::IsZero() const {
        return StringView(_digits) == "0";
    }

    double ExactDecimal::ToDouble() const {
        double magnitude = 0.0;
        if (!IsZero()) {
            const String text = Format("{}e{}", _digits, _exponent);
            const Optional<double> parsed = StringUtils::ParseNumber<double>(text);
            // Out of range either way: the power of the leading digit says which
            const bool huge = static_cast<int64_t>(_digits.size()) + _exponent > 0;
            magnitude = parsed ? *parsed : (huge ? std::numeric_limits<double>::infinity() : 0.0);
        }
        return _negative ? -magnitude : magnitude;
    }

    String ExactDecimal::ToPlainText() const {
        if (IsZero()) {
            return "0";
        }
        String digits = _digits;
        int32_t exponent = _exponent;
        Round(digits, exponent);
        while (digits.back() == '0') {
            digits.pop_back();
            ++exponent;
        }
        String text(_negative ? "-" : "");
        const int32_t point = static_cast<int32_t>(digits.size()) + exponent;
        if (exponent >= 0) {
            text += digits;
            text.append(static_cast<size_t>(exponent), '0');
        } else if (point > 0) {
            text.append(digits.data(), static_cast<size_t>(point));
            text.push_back('.');
            text.append(digits.data() + point, digits.size() - static_cast<size_t>(point));
        } else {
            text += "0.";
            text.append(static_cast<size_t>(-point), '0');
            text += digits;
        }
        return text;
    }

}  // namespace BECore::Migrate
