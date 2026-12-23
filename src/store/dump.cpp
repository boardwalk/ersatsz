
#include "store/dump.h"

#include "record/cbor.h"
#include "record/text.h"
#include "record/value.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace store {

namespace {

constexpr std::string_view kRaw = "raw";

void skip_space(std::string_view& text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\n' || text.front() == '\r' ||
                             text.front() == '\t')) {
        text.remove_prefix(1);
    }
}

} // namespace

std::string format_value(std::string_view value) {
    if (const std::optional<record::Value> decoded = record::read_cbor(value)) {
        return record::write_text(*decoded);
    }
    return std::string(kRaw) + " " +
           record::write_text(record::Value(record::Bytes{std::string(value)}));
}

std::string make_dump(Store& store, std::string_view prefix) {
    std::string out;
    store.scan(prefix, [&](std::string_view key, std::string_view value) {
        out += record::write_text(record::Value(std::string(key)));
        out += ": ";
        out += format_value(value);
        out += '\n';
        return true;
    });
    return out;
}

bool load_dump(Store& store, std::string_view text, std::string* error) {
    const std::string_view start = text;
    const auto fail = [&](const char* problem) {
        if (error != nullptr) {
            const std::string_view done = start.substr(0, start.size() - text.size());
            *error = std::string(problem) + " at line " +
                     std::to_string(1 + std::ranges::count(done, '\n'));
        }
        return false;
    };
    Batch batch;
    skip_space(text);
    while (!text.empty()) {
        const std::optional<record::Value> key = record::take_value(text);
        const std::string* key_text = key ? key->get_if<std::string>() : nullptr;
        if (key_text == nullptr || key_text->empty() || key_text->size() > kMaxKeySize) {
            return fail("no key");
        }
        skip_space(text);
        if (!text.starts_with(':')) {
            return fail("missing colon after a key");
        }
        text.remove_prefix(1);
        skip_space(text);
        const bool is_raw = text.starts_with(kRaw);
        if (is_raw) {
            text.remove_prefix(kRaw.size());
        }
        const std::optional<record::Value> value = record::take_value(text);
        const record::Bytes* bytes = value ? value->get_if<record::Bytes>() : nullptr;
        if (!value || (is_raw && bytes == nullptr)) {
            return fail("missing value for a key");
        }
        batch.put(*key_text, is_raw ? bytes->bytes : record::write_cbor(*value));
        skip_space(text);
    }
    store.write(std::move(batch));
    return true;
}

} // namespace store
