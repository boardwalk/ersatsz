// Checks records and the store: CBOR against the examples in RFC 8949, values
// as text, structs by their fields, and that the store keeps what it is given,
// in order. A program killed while writing must leave each batch whole or
// absent, and one that cannot write must stop.

#include "common/check.h"
#include "files/files.h"
#include "logging/logging.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/hex.h"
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
#include <filesystem>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <print>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#endif

namespace {

using check::expect;

// The RFC gives its examples in hexadecimal.
std::string read_hex(std::string_view text) {
    return record::read_hex(text).value_or("");
}

// Throws if the text is not a value.
record::Value parse_value(std::string_view text) {
    std::optional<record::Value> value = record::read_text(text);
    if (!value) {
        throw std::runtime_error("a check's own text is no value: " + std::string(text));
    }
    return std::move(*value);
}

record::Value make_list(std::vector<record::Value> items) {
    return record::Value(record::List{std::move(items)});
}

record::Value make_map(std::vector<std::pair<std::string, record::Value>> fields) {
    record::Map map;
    for (auto& [name, value] : fields) {
        map.set(std::move(name), std::move(value));
    }
    return record::Value(std::move(map));
}

// The examples of RFC 8949, appendix A.
void check_cbor() {
    using record::Value;
    // A value as text, and its bytes in hexadecimal.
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
        const std::string bytes = read_hex(hex);
        const Value value = parse_value(text);
        writes = writes && record::write_cbor(value) == bytes;
        reads = reads && record::read_cbor(bytes) == value;
    }
    expect(writes, "values are written as in the examples of RFC 8949");
    expect(reads, "values are read back from the examples of RFC 8949");

    // Read but never written: two-byte reals, and numbers in more bytes than they
    // need.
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
    };
    bool lenient = true;
    for (const auto& [text, hex] : read_only) {
        lenient = lenient && record::read_cbor(read_hex(hex)) == parse_value(text);
    }
    const std::optional<Value> not_a_number = record::read_cbor(read_hex("f97e00"));
    expect(lenient && not_a_number && not_a_number->get_if<float>() != nullptr &&
               std::isnan(*not_a_number->get_if<float>()),
           "other valid ways to write CBOR are read too");

    // Bytes that are not a value here, such as tags and names that are repeated or out
    // of order, and values cut short.
    bool refused = true;
    const std::vector<const char*> not_values = {
        "c074323031332d30332d32315432303a30343a30305a",
        "f7",
        "a10102",
        "a2616101616102",
        "a262626202616101",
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
        refused = refused && !record::read_cbor(read_hex(hex));
    }
    expect(refused, "CBOR that is not one of our values is refused");
}

void check_text() {
    using record::Value;
    const Value value = make_map({
        {"number", Value(std::uint64_t{18446744073709551615U})},
        {"below", Value(std::int64_t{INT64_MIN})},
        {"real", Value(100.5F)},
        {"round", Value(2.0F)},
        {"tenth", Value(0.1F)},
        {"wide", Value(0.1)},
        {"minus0", Value(-0.0F)},
        {"far", Value(std::numeric_limits<float>::infinity())},
        {"text", Value("a \"quoted\" \\ line\n\ttab \x01 \xc3\xbc")},
        {"bytes", Value(record::Bytes{std::string("\x00\xff\x10", 3)})},
        {"list", make_list({Value(true), Value(false), Value(record::Null{}), make_list({})})},
        {"map", make_map({{"within", make_map({})}})},
    });
    const std::string text = record::write_text(value);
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
                   "  \"minus0\": -0.0,\n"
                   "  \"number\": 18446744073709551615\n"
                   "}",
           "a value is shown as text, on several lines if it is too long for one");
    if (check::count_failures() > 0) {
        std::println("{}", text);
    }
    expect(record::read_text(text) == value, "a value is read back from text exactly");
    expect(record::write_text(make_list({Value(std::uint64_t{1}), Value("two")})) == "[1, \"two\"]",
           "a short value is shown on one line");
    expect(record::read_text(" { \"a\" :1 ,\n\"b\":[ -2 , 3e2, 1.5_3, NaN ] , } ") &&
               record::read_text("-Infinity_3") == Value(-std::numeric_limits<double>::infinity()),
           "text written by hand is read, with any spacing");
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
        refused = refused && !record::read_text(wrong);
    }
    expect(refused, "text that is not a value is refused");
    std::string_view two = " 1 \"next\"";
    expect(record::take_value(two) == Value(std::uint64_t{1}) && two == " \"next\"",
           "a value is read from the start of a text, and the rest is left");
}

// A cell of a grid, saved as a list of three numbers.
struct Spot {
    std::int32_t x = 0;
    std::int32_t z = 0;
};

record::Value encode(const Spot& spot) {
    return make_list({record::make_value(spot.x), record::make_value(spot.z)});
}

bool decode(const record::Value& value, Spot& spot) {
    const auto* list = value.get_if<record::List>();
    return list != nullptr && list->items.size() == 2 &&
           record::read_value(list->items[0], spot.x) && record::read_value(list->items[1], spot.z);
}

// Has a field of each type.
struct Sample {
    std::uint64_t number = 0;
    std::int16_t small = -3;
    float real = 0.5F;
    bool lit = false;
    std::string name = "unnamed";
    std::vector<Spot> spots;
    std::optional<Spot> home;
    record::Value anything;
    std::vector<std::uint32_t> whole_numbers = {9};
};

template <typename Fields> void describe(Fields& fields, Sample& sample) {
    fields("number", sample.number);
    fields("small", sample.small);
    fields("real", sample.real);
    fields("lit", sample.lit);
    fields("name", sample.name);
    fields("spots", sample.spots);
    fields("home", sample.home);
    fields("anything", sample.anything);
    fields("whole_numbers", sample.whole_numbers);
}

void check_fields() {
    Sample sample;
    sample.number = 7;
    sample.small = -300;
    sample.real = 0.1F;
    sample.lit = true;
    sample.name = "seven";
    sample.spots = {{.x = 1, .z = -2}, {.x = 3, .z = 4}};
    sample.home = Spot{.x = 5, .z = 6};
    sample.anything = make_map({{"a script's own", make_list({record::Value(1.5)})}});
    sample.whole_numbers = {1, 2};
    const record::Value value = record::make_value(sample);
    expect(record::write_text(value) == "{\n"
                                        "  \"lit\": true,\n"
                                        "  \"home\": [5, 6],\n"
                                        "  \"name\": \"seven\",\n"
                                        "  \"real\": 0.1,\n"
                                        "  \"small\": -300,\n"
                                        "  \"spots\": [[1, -2], [3, 4]],\n"
                                        "  \"number\": 7,\n"
                                        "  \"anything\": {\"a script's own\": [1.5_3]},\n"
                                        "  \"whole_numbers\": [1, 2]\n"
                                        "}",
           "a struct is written as a map of its fields");
    Sample back;
    const std::optional<record::Value> from_bytes = record::read_cbor(record::write_cbor(value));
    expect(from_bytes && record::read_value(*from_bytes, back) &&
               record::make_value(back) == value && back.spots.size() == 2 && back.home &&
               back.home->z == 6 && back.small == -300,
           "a struct is read back");

    Sample partial;
    expect(record::read_value(parse_value(R"({"number": 8, "unknown": 1})"), partial) &&
               partial.number == 8 && partial.small == -3 && !partial.home,
           "a missing field keeps its default, and an unknown field is ignored");

    Sample by_hand;
    expect(record::read_value(parse_value(R"({"real": 2, "home": null, "small": 5})"), by_hand) &&
               by_hand.real == 2.0F && by_hand.small == 5,
           "a real number may be written as a whole number, and an optional as null");
    bool refused = true;
    const std::vector<const char*> not_sample = {
        "[]",
        R"({"number": -1})",
        R"({"small": 40000})",
        R"({"name": 1})",
        R"({"lit": 1})",
        R"({"spots": [[1]]})",
        R"({"whole_numbers": [1, 4294967296]})",
        R"({"real": "1"})",
    };
    for (const char* wrong : not_sample) {
        Sample into;
        refused = refused && !record::read_value(parse_value(wrong), into);
    }
    expect(refused, "a value that does not match the struct is refused");
}

void check_records() {
    check_cbor();
    check_text();
    check_fields();
}

std::vector<std::pair<std::string, std::string>> scan_all(const store::Store& store,
                                                          std::string_view prefix) {
    std::vector<std::pair<std::string, std::string>> found;
    store.scan(prefix, [&](std::string_view key, std::string_view value) {
        found.emplace_back(key, value);
        return true;
    });
    return found;
}

void check_store(const std::filesystem::path& folder) {
    using Pairs = std::vector<std::pair<std::string, std::string>>;
    {
        const auto opened = store::Store::open_to_write(folder);
        expect(opened.has_value(), "a missing store is created");
        if (!opened) {
            std::println("  {}", opened.error().reason);
            return;
        }
        const std::unique_ptr<store::Store>& store = *opened;
        expect(!store->get("room/1") && scan_all(*store, "").empty(), "a new store is empty");
        store::Batch batch;
        batch.put("room/2", "two");
        batch.put("room/10", "ten");
        batch.put("room/1", "one");
        batch.put("player/1", std::string("p\0q", 3));
        batch.put("roo", "");
        store->write(std::move(batch));
        expect(store->get("room/10") == "ten" && store->get("player/1") == std::string("p\0q", 3) &&
                   store->get("roo") == "" && !store->get("room/3"),
               "a value given to the store can be read back at once");
        expect(scan_all(*store, "room/") ==
                   Pairs{{"room/1", "one"}, {"room/10", "ten"}, {"room/2", "two"}},
               "a scan returns only the keys with the prefix, in order");
        std::size_t seen = 0;
        store->scan("", [&](std::string_view, std::string_view) { return ++seen < 2; });
        expect(seen == 2, "a scan stops when it is told to");
        store::Batch change;
        change.erase("room/10");
        change.erase("room/never");
        change.put("room/2", "deux");
        store->write(std::move(change));
        store::Batch more;
        more.put("room/3", "three");
        store->write(std::move(more));
        expect(scan_all(*store, "room/") ==
                   Pairs{{"room/1", "one"}, {"room/2", "deux"}, {"room/3", "three"}},
               "batches that remove and add keys are written in order");
        // Changes that are not on the disk yet are seen together with the rest.
        bool same = true;
        for (int round = 0; round < 20; ++round) {
            store::Batch mixed;
            mixed.put(std::format("mix/{}", round), std::to_string(round));
            mixed.put("mix/5", std::format("five {}", round));
            mixed.erase(std::format("mix/{}", round - 2));
            store->write(std::move(mixed));
            const Pairs before = scan_all(*store, "mix/");
            const std::optional<std::string> five = store->get("mix/5");
            store->flush();
            same = same && before == scan_all(*store, "mix/") && five == store->get("mix/5");
        }
        store::Batch clean;
        for (const auto& [key, value] : scan_all(*store, "mix/")) {
            clean.erase(key);
        }
        store->write(std::move(clean));
        expect(same && scan_all(*store, "mix/").empty(),
               "reading gives the same before and after a batch is on the disk");
    }
    const std::unique_ptr<store::Store> again =
        store::Store::open_to_write(folder).value_or(nullptr);
    expect(again && again->get("room/3") == "three" && scan_all(*again, "").size() == 5,
           "the store has its values when it is opened again");
    store::Batch kept;
    kept.put("player/0000000001", record::write_cbor(make_map({{"keys", make_list({})}})));
    kept.put("odd \"key\"", "\xff not CBOR");
    again->write(std::move(kept));
    const std::string dumped = store::make_dump(*again);
    expect(dumped.starts_with("\"odd \\\"key\\\"\": raw h'ff206e6f742043424f52'\n"
                              "\"player/0000000001\": {\"keys\": []}\n") &&
               store::make_dump(*again, "player/0") == "\"player/0000000001\": {\"keys\": []}\n",
           "a store is shown as text, a key and its value on each line, in order");
    const std::unique_ptr<store::Store> copy =
        store::Store::open_to_write(folder.parent_path() / "copy").value_or(nullptr);
    expect(copy && store::load_dump(*copy, dumped) && store::make_dump(*copy) == dumped &&
               copy->get("odd \"key\"") == "\xff not CBOR",
           "a store loaded from that text has the same contents");
    if (!copy) {
        return;
    }
    const auto refused = store::load_dump(*copy, "\"a\": 1\n\"b\" 2\n");
    expect(!refused && refused.error() == "missing colon after a key at line 2" &&
               !copy->get("a") && !store::load_dump(*copy, "1: 2") &&
               !store::load_dump(*copy, "\"a\": raw 1"),
           "text that is not a store's is refused as a whole, and the error says where");
    const std::filesystem::path file = folder / "not-a-folder";
    expect(files::write(file, "in the way"), "a file is written");
    const auto blocked = store::Store::open_to_write(file);
    expect(!blocked && !blocked.error().is_in_use && !blocked.error().reason.empty(),
           "a store that cannot be opened is refused, and the error says why");
}

// Two programs that change a store would overwrite each other's work.
void check_lock(const std::filesystem::path& folder) {
    expect(!store::Store::open(folder), "a store that does not exist cannot be read");
    std::unique_ptr<store::Store> store = store::Store::open_to_write(folder).value_or(nullptr);
    expect(store != nullptr, "a store is made");
    if (!store) {
        return;
    }
    const auto second = store::Store::open_to_write(folder);
    expect(!second && second.error().is_in_use, "a store can be open for changes only once");
    store.reset();
    expect(store::Store::open_to_write(folder).has_value(),
           "a store that was closed can be opened again");
}

// Every batch puts one number under all of these keys.
constexpr std::array<const char*, 4> kCrashKeys = {"crash/a", "crash/b", "crash/c", "crash/d"};

int write_until_stopped(const std::filesystem::path& folder) {
    const std::unique_ptr<store::Store> store =
        store::Store::open_to_write(folder).value_or(nullptr);
    if (!store) {
        return 1;
    }
    for (std::uint64_t round = 1;; ++round) {
        store::Batch batch;
        for (const char* key : kCrashKeys) {
            // Long enough that a batch fills more than a page or two.
            batch.put(key, std::to_string(round) + std::string(3000, '.'));
        }
        store->write(std::move(batch));
        if (round % 8 == 0) {
            store->flush();
        }
    }
}

#ifndef _WIN32
// Kills a forked copy that is writing, a little later each round. No store may
// be open here, as fork copies only one thread.
void check_stopping(const std::filesystem::path& folder) {
    bool whole = true;
    bool wrote = false;
    std::uint64_t last = 0;
    for (int round = 0; round < 6; ++round) {
        const pid_t child = fork();
        if (child == 0) {
            _exit(write_until_stopped(folder));
        }
        // kill(-1) would stop every program of this user.
        if (child < 0) {
            expect(false, "a copy of the check is started");
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60 + (round * 25)));
        kill(child, SIGKILL);
        int status = 0;
        waitpid(child, &status, 0);
        const std::unique_ptr<store::Store> store =
            store::Store::open_to_write(folder).value_or(nullptr);
        if (!store) {
            whole = false;
            break;
        }
        const std::optional<std::string> first = store->get(kCrashKeys.front());
        for (const char* key : kCrashKeys) {
            whole = whole && store->get(key) == first;
        }
        const std::uint64_t now = first ? std::stoull(*first) : 0;
        // Each run starts counting again, so this only checks that it wrote.
        wrote = wrote || now > 0;
        last = now;
    }
    expect(whole, "a program killed while it writes leaves each batch whole or absent");
    expect(wrote && last > 0, "the batches written before the program was killed are there");
}

// Expects that a forked copy which opens the store and then runs `fail` is stopped by
// abort, and that its log has `said`.
void expect_stopped(const std::filesystem::path& folder, std::string_view said,
                    const std::function<void(store::Store&)>& fail) {
    const std::filesystem::path log = folder.parent_path() / "failed.log";
    const pid_t child = fork();
    if (child == 0) {
#ifdef __linux__
        // The crash is on purpose, so it should leave no core dump.
        static_cast<void>(prctl(PR_SET_DUMPABLE, 0));
#endif
        static_cast<void>(std::freopen("/dev/null", "w", stderr));
        const std::unique_ptr<store::Store> store =
            store::Store::open_to_write(folder).value_or(nullptr);
        if (store && logging::write_to_file(log)) {
            fail(*store);
        }
        _exit(1);
    }
    if (child < 0) {
        expect(false, "a copy of the check is started");
        return;
    }
    int status = 0;
    waitpid(child, &status, 0);
    expect(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
           "a program is stopped by abort when its store fails");
    expect(files::read(log).value_or("").contains(std::format("{} {}: ", said, folder.string())),
           "the log says which store failed, and at what");
}

void check_failures(const std::filesystem::path& folder) {
    const auto write = [](store::Store& store, std::string key, std::string value) {
        store::Batch batch;
        batch.put(std::move(key), std::move(value));
        store.write(std::move(batch));
    };
    if (const auto store = store::Store::open_to_write(folder)) {
        write(**store, "first", "one");
    }
    expect_stopped(folder, "could not write to the store in", [&](store::Store& store) {
        // Fails like a full disk.
        constexpr rlim_t kLargestFile = rlim_t{256} * 1024;
        const rlimit limit{.rlim_cur = kLargestFile, .rlim_max = kLargestFile};
        static_cast<void>(std::signal(SIGXFSZ, SIG_IGN));
        static_cast<void>(setrlimit(RLIMIT_FSIZE, &limit));
        write(store, "large", std::string(4 * kLargestFile, '.'));
        write(store, "small", "it would fit");
        store.flush();
    });
    expect_stopped(folder, "could not read the store in",
                   [](store::Store& store) { static_cast<void>(store.get("")); });
    const std::unique_ptr<store::Store> store =
        store::Store::open_to_write(folder).value_or(nullptr);
    expect(store && scan_all(*store, "").size() == 1 && store->get("first") == "one",
           "nothing is written after a write that failed, and what was there before stays");
}
#endif

} // namespace

int main() {
    return check::run_checks([] {
        const check::Folder folder("storecheck");
        check_records();
        check_store(folder / "store");
        check_lock(folder / "lock");
#ifndef _WIN32
        check_stopping(folder / "stopped");
        check_failures(folder / "failing");
#endif
        return check::print_summary("ersatsz-storecheck");
    });
}
