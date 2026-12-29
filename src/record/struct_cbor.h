#pragma once

#include "record/cbor.h"
#include "record/fields.h"

#include <optional>
#include <string>
#include <string_view>

// Turns structs into the bytes that are stored, and back.
namespace record {

template <typename T> [[nodiscard]] std::string encode_cbor(const T& object) {
    return write_cbor(make_value(object));
}

// Returns false if the bytes are damaged or do not match the struct.
template <typename T> [[nodiscard]] bool decode_cbor(std::string_view bytes, T& object) {
    const std::optional<Value> value = read_cbor(bytes);
    return value && read_value(*value, object);
}

} // namespace record
