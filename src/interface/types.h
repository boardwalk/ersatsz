#pragma once

#include "record/fields.h"

#include <algorithm>
#include <concepts>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace interface {

// Writes Luau types for structs with a describe() function.
class Types {
public:
    template <typename T> [[nodiscard]] std::string get_type() {
        if constexpr (std::same_as<T, bool>) {
            return "boolean";
        } else if constexpr (std::is_arithmetic_v<T>) {
            return "number";
        } else if constexpr (std::same_as<T, std::string>) {
            return "string";
        } else if constexpr (record::detail::IsVector<T>::value) {
            return "{ " + get_type<typename T::value_type>() + " }";
        } else if constexpr (record::detail::IsOptional<T>::value) {
            return get_type<typename T::value_type>() + "?";
        } else {
            const std::string name(T::kType);
            if (std::ranges::find(named_, name) == named_.end()) {
                named_.push_back(name);
                std::string declaration = "export type " + name + " = {\n";
                for (const auto& [field, type] : get_fields<T>()) {
                    declaration += "    ";
                    declaration += field;
                    declaration += ": ";
                    declaration += type;
                    declaration += ",\n";
                }
                declarations_ += declaration;
                declarations_ += "}\n";
            }
            return name;
        }
    }

    template <typename T>
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> get_fields() {
        if constexpr (std::is_empty_v<T>) {
            return {};
        } else {
            FieldCollector collector{.types = *this, .fields = {}};
            T thing{};
            describe(collector, thing);
            return collector.fields;
        }
    }

    [[nodiscard]] const std::string& get_declarations() const {
        return declarations_;
    }

private:
    struct FieldCollector {
        Types& types;
        std::vector<std::pair<std::string, std::string>> fields;

        template <typename T> void operator()(std::string_view name, T& /*field*/) {
            fields.emplace_back(std::string(name), types.get_type<T>());
        }
    };

    std::vector<std::string> named_;
    std::string declarations_;
};

template <typename... Each>
std::string write_request_type(Types& types, const std::variant<Each...>* /*which*/) {
    std::string text;
    const auto add = [&]<typename One>(const One* /*which*/) {
        if constexpr (requires { One::kWhat; }) {
            text += "    | { what: \"" + std::string(One::kWhat) + "\"";
            for (const auto& [field, type] : types.get_fields<One>()) {
                text += ", ";
                text += field;
                text += ": ";
                text += type;
            }
            text += " }\n";
        }
    };
    (add(static_cast<const Each*>(nullptr)), ...);
    return text;
}

} // namespace interface
