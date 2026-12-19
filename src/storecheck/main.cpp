// Checks records and the store they are kept in: that values are written as
// CBOR as RFC 8949's own examples are, and read back; that a value shown as
// text reads back the same; that a struct is kept as the fields it says it
// has, and that an older and a newer program read what the other kept;
// that what is given to the store is read back, in order, and is
// there when the store is opened again; and that a program stopped dead
// while it writes leaves every batch it gave whole or not there at all.
// Works in a folder of its own under the system's temporary folder, and
// takes it away after.
//
//     ersatsz-storecheck

#include "record/cbor.h"
#include "record/fields.h"
#include "record/text.h"
#include "record/value.h"
#include "store/dump.h"
#include "store/store.h"

#include <array>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

int checks = 0;
int failures = 0;

void expect(bool ok, const char* what) {
    checks += 1;
    if (!ok) {
        failures += 1;
        std::printf("FAILED: %s\n", what);
    }
}

// Bytes from hexadecimal, as the RFC's examples are given.
std::string from_hex(std::string_view hex) {
    std::string bytes;
    for (std::size_t at = 0; at + 1 < hex.size(); at += 2) {
        bytes.push_back(static_cast<char>(std::stoi(std::string(hex.substr(at, 2)), nullptr, 16)));
    }
    return bytes;
}

// The value some text is: the checks write their own values so.
record::Value parsed(std::string_view text) {
    std::optional<record::Value> value = record::value_of_text(text);
    if (!value) {
        throw std::runtime_error("a check's own text is no value: " + std::string(text));
    }
    return std::move(*value);
}

record::Value list_of(std::vector<record::Value> items) {
    return record::Value(record::List{std::move(items)});
}

record::Value map_of(std::vector<std::pair<std::string, record::Value>> fields) {
    record::Map map;
    for (auto& [name, value] : fields) {
        map.set(std::move(name), std::move(value));
    }
    return record::Value(std::move(map));
}

// Values as CBOR: the examples of RFC 8949's appendix A that are values
// here, each written as the RFC writes it and read back; and those of
// them that the RFC writes otherwise than is done here, read.
void checks_cbor() {
    using record::Value;
    // A value, as text, and its bytes in hexadecimal.
    using Example = std::pair<const char*, const char*>;
    const std::vector<Example> written = {
        {"0", "00"},
        {"1", "01"},
        {"10", "0a"},
        {"23", "17"},
        {"24", "1818"},
        {"25", "1819"},
        {"100", "1864"},
        {"1000", "1903e8"},
        {"1000000", "1a000f4240"},
        {"1000000000000", "1b000000e8d4a51000"},
        {"18446744073709551615", "1bffffffffffffffff"},
        {"-1", "20"},
        {"-10", "29"},
        {"-100", "3863"},
        {"-1000", "3903e7"},
        {"100000.0", "fa47c35000"},
        {"3.4028234663852886e+38", "fa7f7fffff"},
        {"1.1_3", "fb3ff199999999999a"},
        {"1.0e+300_3", "fb7e37e43c8800759c"},
        {"-4.1_3", "fbc010666666666666"},
        {"false", "f4"},
        {"true", "f5"},
        {"null", "f6"},
        {"h''", "40"},
        {"h'01020304'", "4401020304"},
        {R"("")", "60"},
        {R"("a")", "6161"},
        {R"("IETF")", "6449455446"},
        {R"("\"\\")", "62225c"},
        {"\"\xc3\xbc\"", "62c3bc"},
        {"[]", "80"},
        {"[1, 2, 3]", "83010203"},
        {"[1, [2, 3], [4, 5]]", "8301820203820405"},
        {"{}", "a0"},
        {R"({"a": 1, "b": [2, 3]})", "a26161016162820203"},
        {R"(["a", {"b": "c"}])", "826161a161626163"},
        {
            R"({"e": "E", "a": "A", "d": "D", "b": "B", "c": "C"})",
            "a56161614161626142616361436164614461656145",
        },
    };
    bool writes = true;
    bool reads = true;
    for (const auto& [text, hex] : written) {
        const std::string bytes = from_hex(hex);
        const Value value = parsed(text);
        writes = writes && record::cbor_of(value) == bytes;
        reads = reads && record::value_of_cbor(bytes) == value;
    }
    expect(writes, "values are written as RFC 8949's examples are");
    expect(reads, "and read back from them");

    // Real numbers of two bytes, which are read and never written; numbers
    // in more bytes than they need; a map with its names out of order.
    const std::vector<Example> read_only = {
        {"0.0", "f90000"},
        {"-0.0", "f98000"},
        {"1.0", "f93c00"},
        {"1.5", "f93e00"},
        {"65504.0", "f97bff"},
        {"5.960464477539063e-8", "f90001"},
        {"0.00006103515625", "f90400"},
        {"-4.0", "f9c400"},
        {"Infinity", "f97c00"},
        {"-Infinity", "f9fc00"},
        {"1", "1b0000000000000001"},
        {R"("a")", "7a0000000161"},
        {R"({"a": 1, "bb": 2})", "a262626202616101"},
    };
    bool lenient = true;
    for (const auto& [text, hex] : read_only) {
        lenient = lenient && record::value_of_cbor(from_hex(hex)) == parsed(text);
    }
    const std::optional<Value> not_a_number = record::value_of_cbor(from_hex("f97e00"));
    expect(lenient && not_a_number && not_a_number->as<float>() != nullptr &&
               std::isnan(*not_a_number->as<float>()),
           "CBOR that another program might write otherwise is read all the same");

    // Not values: a tag, undefined, a map with a number for a name or a name
    // twice, a number too far below nought, lengths not given, bytes left
    // over, and anything cut short.
    bool refused = true;
    const std::vector<const char*> not_values = {
        "c074323031332d30332d32315432303a30343a30305a",
        "f7",
        "a10102",
        "a2616101616102",
        "3bffffffffffffffff",
        "9f01ff",
        "bf616101ff",
        "7f616161ff",
        "0000",
        "",
        "18",
        "6261",
        "8301",
        "a16161",
        "fa47c3",
    };
    for (const char* hex : not_values) {
        refused = refused && !record::value_of_cbor(from_hex(hex));
    }
    expect(refused, "and what is no value here is not read as one");
}

// Values as text.
void checks_text() {
    using record::Value;
    const Value value = map_of({
        {"number", Value(std::uint64_t{18446744073709551615U})},
        {"below", Value(std::int64_t{INT64_MIN})},
        {"real", Value(100.5F)},
        {"round", Value(2.0F)},
        {"tenth", Value(0.1F)},
        {"wide", Value(0.1)},
        {"nought", Value(-0.0F)},
        {"far", Value(std::numeric_limits<float>::infinity())},
        {"text", Value("a \"quoted\" \\ line\n\ttab \x01 \xc3\xbc")},
        {"bytes", Value(record::Bytes{std::string("\x00\xff\x10", 3)})},
        {"list", list_of({Value(true), Value(false), Value(record::Nothing{}), list_of({})})},
        {"map", map_of({{"within", map_of({})}})},
    });
    const std::string text = record::text_of(value);
    expect(text == "{\n"
                   "  \"far\": Infinity,\n"
                   "  \"map\": {\"within\": {}},\n"
                   "  \"list\": [true, false, null, []],\n"
                   "  \"real\": 100.5,\n"
                   "  \"text\": \"a \\\"quoted\\\" \\\\ line\\n\\ttab \\u0001 \xc3\xbc\",\n"
                   "  \"wide\": 0.1_3,\n"
                   "  \"below\": -9223372036854775808,\n"
                   "  \"bytes\": h'00ff10',\n"
                   "  \"round\": 2.0,\n"
                   "  \"tenth\": 0.1,\n"
                   "  \"nought\": -0.0,\n"
                   "  \"number\": 18446744073709551615\n"
                   "}",
           "a value is shown as text, one too long for a line over several");
    if (failures > 0) {
        std::printf("%s\n", text.c_str());
    }
    expect(record::value_of_text(text) == value, "and reads back from it the same, bit for bit");
    expect(record::text_of(list_of({Value(std::uint64_t{1}), Value("two")})) == "[1, \"two\"]",
           "one short enough is on one line");
    expect(record::value_of_text(" { \"a\" :1 ,\n\"b\":[ -2 , 3e2, 1.5_3, NaN ] , } ") &&
               record::value_of_text("-Infinity_3") ==
                   Value(-std::numeric_limits<double>::infinity()),
           "text written by hand is read, spaced as it likes");
    bool refused = true;
    const std::vector<const char*> not_text = {
        "",
        "{",
        "[1 2]",
        R"({"a" 1})",
        "{a: 1}",
        R"({"a": 1, "a": 2})",
        R"("open)",
        "h'0'",
        "h'0g'",
        "1 2",
        "--1",
        "tru",
        "1.5.5",
        R"("\q")",
        "99999999999999999999",
        "-9223372036854775809",
    };
    for (const char* wrong : not_text) {
        refused = refused && !record::value_of_text(wrong);
    }
    expect(refused, "and text that is no value is not read as one");
    std::string_view two = " 1 \"next\"";
    expect(record::take_value(two) == Value(std::uint64_t{1}) && two == " \"next\"",
           "a value is taken from the front of text, and the rest left");
}

// A cell of a grid, kept as a list of its three numbers, not as a map.
struct Spot {
    std::int32_t x = 0;
    std::int32_t z = 0;
};

record::Value kept(const Spot& spot) {
    return list_of({record::value_of(spot.x), record::value_of(spot.z)});
}

bool kept_as(const record::Value& value, Spot& spot) {
    const auto* list = value.as<record::List>();
    return list != nullptr && list->items.size() == 2 && record::read(list->items[0], spot.x) &&
           record::read(list->items[1], spot.z);
}

// Something kept as a newer program has it, and as an older one had it.
struct Newer {
    std::uint64_t number = 0;
    std::int16_t small = -3;
    float real = 0.5F;
    bool lit = false;
    std::string name = "unnamed";
    std::vector<Spot> spots;
    std::optional<Spot> home;
    record::Value anything;
    // What the older one had not got.
    std::vector<std::uint32_t> added = {9};
};

template <typename Fields> void describe(Fields& fields, Newer& newer) {
    fields("number", newer.number);
    fields("small", newer.small);
    fields("real", newer.real);
    fields("lit", newer.lit);
    fields("name", newer.name);
    fields("spots", newer.spots);
    fields("home", newer.home);
    fields("anything", newer.anything);
    fields("added", newer.added);
}

struct Older {
    std::uint64_t number = 0;
    std::string name = "unnamed";
};

template <typename Fields> void describe(Fields& fields, Older& older) {
    fields("number", older.number);
    fields("name", older.name);
}

void checks_fields() {
    Newer newer;
    newer.number = 7;
    newer.small = -300;
    newer.real = 0.1F;
    newer.lit = true;
    newer.name = "seven";
    newer.spots = {{.x = 1, .z = -2}, {.x = 3, .z = 4}};
    newer.home = Spot{.x = 5, .z = 6};
    newer.anything = map_of({{"a script's own", list_of({record::Value(1.5)})}});
    newer.added = {1, 2};
    const record::Value value = record::value_of(newer);
    expect(record::text_of(value) == "{\n"
                                     "  \"lit\": true,\n"
                                     "  \"home\": [5, 6],\n"
                                     "  \"name\": \"seven\",\n"
                                     "  \"real\": 0.1,\n"
                                     "  \"added\": [1, 2],\n"
                                     "  \"small\": -300,\n"
                                     "  \"spots\": [[1, -2], [3, 4]],\n"
                                     "  \"number\": 7,\n"
                                     "  \"anything\": {\"a script's own\": [1.5_3]}\n"
                                     "}",
           "a struct is kept as a map of the fields it says it has");
    Newer back;
    const std::optional<record::Value> from_bytes = record::value_of_cbor(record::cbor_of(value));
    expect(from_bytes && record::read(*from_bytes, back) && record::value_of(back) == value &&
               back.spots.size() == 2 && back.home && back.home->z == 6 && back.small == -300,
           "and reads back from it");

    Older older;
    expect(record::read(value, older) && older.number == 7 && older.name == "seven",
           "an older program reads what it knows of what a newer one kept");
    older.number = 8;
    Newer from_older;
    expect(record::read(record::value_of(older), from_older) && from_older.number == 8 &&
               from_older.added == std::vector<std::uint32_t>{9} && from_older.small == -3 &&
               !from_older.home,
           "and a newer one what an older one kept, with what it had not as it is made");

    Newer by_hand;
    expect(record::read(parsed(R"({"real": 2, "home": null, "small": 5})"), by_hand) &&
               by_hand.real == 2.0F && by_hand.small == 5,
           "a real number may be written whole, and an optional as nothing");
    bool refused = true;
    const std::vector<const char*> not_newer = {
        "[]",
        R"({"number": -1})",
        R"({"small": 40000})",
        R"({"name": 1})",
        R"({"lit": 1})",
        R"({"spots": [[1]]})",
        R"({"added": [1, 4294967296]})",
        R"({"real": "1"})",
    };
    for (const char* wrong : not_newer) {
        Newer into;
        refused = refused && !record::read(parsed(wrong), into);
    }
    expect(refused, "a value that is not what a struct is kept as is not read as one");
}

void checks_records() {
    checks_cbor();
    checks_text();
    checks_fields();
}

std::vector<std::pair<std::string, std::string>> scanned(store::Store& store,
                                                         std::string_view prefix) {
    std::vector<std::pair<std::string, std::string>> found;
    store.scan(prefix, [&](std::string_view key, std::string_view value) {
        found.emplace_back(key, value);
        return true;
    });
    return found;
}

void checks_store(const std::filesystem::path& folder) {
    using Pairs = std::vector<std::pair<std::string, std::string>>;
    {
        std::string why;
        const std::unique_ptr<store::Store> store = store::Store::open(folder, &why);
        expect(store != nullptr, "a store is made where there is none");
        if (!store) {
            std::printf("  %s\n", why.c_str());
            return;
        }
        expect(!store->get("site/1") && scanned(*store, "").empty(), "and is empty");
        store::Batch batch;
        batch.put("site/2", "two");
        batch.put("site/10", "ten");
        batch.put("site/1", "one");
        batch.put("player/1", std::string("p\0q", 3));
        batch.put("sit", "");
        store->write(std::move(batch));
        expect(store->get("site/10") == "ten" && store->get("player/1") == std::string("p\0q", 3) &&
                   store->get("sit") == "" && !store->get("site/3"),
               "what is given to be written is read back at once");
        expect(scanned(*store, "site/") ==
                   Pairs{{"site/1", "one"}, {"site/10", "ten"}, {"site/2", "two"}},
               "keys that begin alike are gone through in order, and no others");
        std::size_t seen = 0;
        store->scan("", [&](std::string_view, std::string_view) { return ++seen < 2; });
        expect(seen == 2, "going through them stops when it is told to");
        store::Batch change;
        change.erase("site/10");
        change.erase("site/never");
        change.put("site/2", "deux");
        store->write(std::move(change));
        store::Batch more;
        more.put("site/3", "three");
        store->write(std::move(more));
        expect(store->flush() &&
                   scanned(*store, "site/") ==
                       Pairs{{"site/1", "one"}, {"site/2", "deux"}, {"site/3", "three"}},
               "keys are taken out and put again, batch after batch in the order given");
        store::Batch bad;
        bad.put("site/4", "four");
        bad.put(std::string(store::kLongestKey + 1, 'k'), "too long a key");
        store::Batch good;
        good.put("site/5", "five");
        const bool lost_before = store->lost();
        store->write(std::move(bad));
        store->write(std::move(good));
        expect(!store->flush() && !store->get("site/4") && store->flush(),
               "a batch that cannot be written is not written in part, and that is told once");
        expect(!lost_before && store->lost() && !store->lost(),
               "and told once more to whoever asks without waiting");
        expect(store->get("site/5") == "five", "and a batch given with it is written all the same");
    }
    const std::unique_ptr<store::Store> again = store::Store::open(folder);
    expect(again && again->get("site/3") == "three" && scanned(*again, "").size() == 6,
           "what was written is there when the store is opened again");
    // As text, and back into another store.
    store::Batch kept;
    kept.put("player/0000000001", record::cbor_of(map_of({{"keys", list_of({})}})));
    kept.put("odd \"key\"", "\xff not CBOR");
    again->write(std::move(kept));
    const std::string dumped = store::dump(*again);
    expect(dumped.starts_with("\"odd \\\"key\\\"\": raw h'ff206e6f742043424f52'\n"
                              "\"player/0000000001\": {\"keys\": []}\n") &&
               store::dump(*again, "player/0") == "\"player/0000000001\": {\"keys\": []}\n",
           "a store is shown as text, a key and its value to a line, in order");
    const std::unique_ptr<store::Store> copy = store::Store::open(folder.parent_path() / "copy");
    std::string where;
    expect(copy && store::load(*copy, dumped) && store::dump(*copy) == dumped &&
               copy->get("odd \"key\"") == "\xff not CBOR",
           "and a store given that text holds the same");
    expect(copy && !store::load(*copy, "\"a\": 1\n\"b\" 2\n", &where) && !copy->get("a") &&
               where == "no colon after a key at line 2" && !store::load(*copy, "1: 2") &&
               !store::load(*copy, "\"a\": raw 1"),
           "text that is not a store's is not taken, in part or at all, and where is said");
    const std::filesystem::path file = folder / "not-a-folder";
    std::ofstream(file, std::ios::binary) << "in the way";
    std::string why;
    expect(!store::Store::open(file, &why) && !why.empty(),
           "a store that cannot be opened is not, and why is said");
}

// What the program that is stopped writes: batch after batch, each putting
// the same number under every one of these keys.
constexpr std::array<const char*, 4> kCrashKeys = {"crash/a", "crash/b", "crash/c", "crash/d"};

int writes_until_stopped(const std::filesystem::path& folder) {
    const std::unique_ptr<store::Store> store = store::Store::open(folder);
    if (!store) {
        return 1;
    }
    for (std::uint64_t round = 1;; ++round) {
        store::Batch batch;
        for (const char* key : kCrashKeys) {
            // Long enough that a batch is more than a page or two.
            batch.put(key, std::to_string(round) + std::string(3000, '.'));
        }
        store->write(std::move(batch));
        if (round % 8 == 0) {
            static_cast<void>(store->flush());
        }
    }
}

#ifndef _WIN32
// Starts a copy of this program writing to a store, stops it dead a little
// later, and looks at what it left: several times, a little later each
// time. No store is open here when the copy is made, so there is only the
// one thread to copy.
void checks_stopping(const std::filesystem::path& folder) {
    bool whole = true;
    bool wrote = false;
    std::uint64_t last = 0;
    for (int round = 0; round < 6; ++round) {
        const pid_t child = fork();
        if (child == 0) {
            _exit(writes_until_stopped(folder));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60 + (round * 25)));
        kill(child, SIGKILL);
        int status = 0;
        waitpid(child, &status, 0);
        const std::unique_ptr<store::Store> store = store::Store::open(folder);
        if (!store) {
            whole = false;
            break;
        }
        const std::optional<std::string> first = store->get(kCrashKeys.front());
        for (const char* key : kCrashKeys) {
            whole = whole && store->get(key) == first;
        }
        const std::uint64_t now = first ? std::stoull(*first) : 0;
        // Each run starts its count again, so only that it wrote is looked for.
        wrote = wrote || now > 0;
        last = now;
    }
    expect(whole, "a program stopped dead as it writes leaves each batch whole or not there");
    expect(wrote && last > 0, "and what it had written before is there");
}
#endif

} // namespace

int main() {
    try {
        const std::filesystem::path folder =
            std::filesystem::temp_directory_path() /
            ("ersatsz-storecheck-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        checks_records();
        checks_store(folder / "store");
#ifndef _WIN32
        checks_stopping(folder / "stopped");
#endif
        std::error_code error;
        std::filesystem::remove_all(folder, error);
    } catch (const std::exception& error) {
        std::printf("FAILED: %s\n", error.what());
        failures += 1;
    }
    std::printf("ersatsz-storecheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
