// FenOsa · 2026-12-23 · GPL-3.0
#include "include/configs/clash/Scalars.h"

#include <cmath>
#include <utility>

#include <QByteArray>
#include <QString>

namespace clash::Scalars {
    namespace {
        // fkYAML keeps numbers above the signed range unsigned and refuses to give them as signed ones; is_uint() is true for
        // every number that is not negative.
        std::string digitsOf(const fkyaml::node &number) {
            return number.is_uint() ? std::to_string(number.as_uint()) : std::to_string(number.as_int());
        }

        QString trimmedText(const fkyaml::node &value) {
            return QString::fromStdString(value.as_str()).trimmed();
        }

        template <typename Integer>
        std::optional<int> asInt(Integer number) {
            return std::in_range<int>(number) ? std::optional<int>(static_cast<int>(number)) : std::nullopt;
        }
    } // namespace

    std::optional<int> wholeNumber(const fkyaml::node &value) {
        if (value.is_integer()) return value.is_uint() ? asInt(value.as_uint()) : asInt(value.as_int());
        if (value.is_float_number()) {
            const double number = value.as_float();
            constexpr double beyondInt = 1e12;
            const bool isWhole = std::abs(number) < beyondInt && std::trunc(number) == number;
            return isWhole ? asInt(static_cast<long long>(number)) : std::nullopt;
        }
        if (value.is_string()) {
            bool isNumber = false;
            const int number = trimmedText(value).toInt(&isNumber, 10);
            if (isNumber) return number;
        }
        return std::nullopt;
    }

    std::optional<bool> trueOrFalse(const fkyaml::node &value) {
        if (value.is_boolean()) return value.as_bool();
        if (value.is_float_number()) return std::nullopt;
        if (value.is_string()) {
            const auto word = trimmedText(value).toLower();
            if (word == QLatin1String("true") || word == QLatin1String("1")) return true;
            if (word == QLatin1String("false") || word == QLatin1String("0")) return false;
            return std::nullopt;
        }
        const auto number = wholeNumber(value);
        return number == 0 || number == 1 ? std::optional<bool>(number == 1) : std::nullopt;
    }

    std::optional<std::string> text(const fkyaml::node &value) {
        if (value.is_string()) return value.as_str();
        if (value.is_integer()) return digitsOf(value);
        if (value.is_float_number()) return QByteArray::number(value.as_float(), 'g', 15).toStdString();
        if (value.is_boolean()) return value.as_bool() ? "true" : "false";
        return std::nullopt;
    }

    std::string shown(const fkyaml::node &value) {
        if (value.is_sequence()) return "[…]";
        if (value.is_mapping()) return "{…}";
        return text(value).value_or(std::string());
    }
} // namespace clash::Scalars
