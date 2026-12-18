// See dump.h.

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

std::string shown(std::string_view value) {
    if (const std::optional<record::Value> read = record::value_of_cbor(value)) {
        return record::text_of(*read);
    }
    return std::string(kRaw) + " " +
           record::text_of(record::Value(record::Bytes{std::string(value)}));
}

std::string dump(Store& store, std::string_view prefix) {
    std::string out;
    store.scan(prefix, [&](std::string_view key, std::string_view value) {
        out += record::text_of(record::Value(std::string(key)));
        out += ": ";
        out += shown(value);
        out += '\n';
        return true;
    });
    return out;
}

bool load(Store& store, std::string_view text, std::string* why) {
    const std::string_view all = text;
    const auto failed = [&](const char* what) {
        if (why != nullptr) {
            const std::string_view before = all.substr(0, all.size() - text.size());
            *why = std::string(what) + " at line " +
                   std::to_string(1 + std::ranges::count(before, '\n'));
        }
        return false;
    };
    Batch batch;
    skip_space(text);
    while (!text.empty()) {
        const std::optional<record::Value> key = record::take_value(text);
        const std::string* name = key ? key->as<std::string>() : nullptr;
        if (name == nullptr || name->empty() || name->size() > kLongestKey) {
            return failed("no key");
        }
        skip_space(text);
        if (!text.starts_with(':')) {
            return failed("no colon after a key");
        }
        text.remove_prefix(1);
        skip_space(text);
        const bool raw = text.starts_with(kRaw);
        if (raw) {
            text.remove_prefix(kRaw.size());
        }
        const std::optional<record::Value> value = record::take_value(text);
        const record::Bytes* bytes = value ? value->as<record::Bytes>() : nullptr;
        if (!value || (raw && bytes == nullptr)) {
            return failed("no value for a key");
        }
        batch.put(*name, raw ? bytes->bytes : record::cbor_of(*value));
        skip_space(text);
    }
    store.write(std::move(batch));
    return true;
}

} // namespace store
