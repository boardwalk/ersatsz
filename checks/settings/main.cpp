// Checks the settings file: that it is written with every setting at its
// default when there is none, that what it sets is used and kept, that what
// is wrong in it is reported and left alone, and that a change while the
// client runs is taken. Works in a folder of its own under the system's
// temporary folder, and takes it away after.
//
//     ersatsz-settingscheck

#include "settings/settings.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <unistd.h>

namespace {

enum class Shape : std::uint8_t { Round, Square };

const settings::Section kShapes("shapes", "Settings to check with.");
const settings::Number kSize(kShapes, "size", 2.5F, 0.0F, 10.0F, "how big");
const settings::Truth kShown(kShapes, "shown", true, "whether it is shown");
const settings::Choice<Shape> kShape(kShapes, "shape", Shape::Round,
                                     {{"round", Shape::Round}, {"square", Shape::Square}},
                                     "what it looks like");
const settings::Number kCount(kShapes, "count", 3.0F, 1.0F, 9.0F, "how many",
                              settings::Reload::AtStart);

const settings::Section kMore("more", "Another section,\nwith two lines of help.");
const settings::Number kSpeed(kMore, "speed", 0.15F, 0.0F, 1.0F, "how quick");

int checks = 0;
int failures = 0;

void expect(bool ok, const char* what) {
    checks += 1;
    if (!ok) {
        failures += 1;
        std::printf("FAILED: %s\n", what);
    }
}

std::string text_of(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

bool has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

bool at_defaults() {
    return kSize.get() == 2.5F && kShown.get() && kShape.get() == Shape::Round &&
           kCount.get() == 3.0F && kSpeed.get() == 0.15F;
}

void check(const std::filesystem::path& folder) {
    const std::filesystem::path file = folder / "settings.luau";

    settings::load(std::nullopt);
    expect(at_defaults() && !std::filesystem::exists(file),
           "with no file, every setting is at its default and nothing is written");

    settings::load(file);
    const std::string fresh = text_of(file);
    expect(at_defaults() && has(fresh, "-- size = 2.5,") && has(fresh, "-- speed = 0.15,") &&
               has(fresh, "-- shape = \"round\",") && has(fresh, "-- shown = true,") &&
               has(fresh, "-- how many (at start)") && has(fresh, "    -- with two lines of help."),
           "a missing file is written, every setting described and commented out at its default");
    settings::load(file);
    expect(at_defaults() && text_of(file) == fresh,
           "the file written with the defaults reads back as the defaults, and is left as it is");

    write(file, "return {\n"
                "    shapes = { size = 4, shown = false, shape = \"square\", count = 5 },\n"
                "    more = { speed = 0.25 },\n"
                "}\n");
    settings::load(file);
    const std::string kept = text_of(file);
    expect(kSize.get() == 4.0F && !kShown.get() && kShape.get() == Shape::Square &&
               kCount.get() == 5.0F && kSpeed.get() == 0.25F,
           "what the file sets is used");
    expect(has(kept, "        size = 4, -- default 2.5\n") &&
               has(kept, "        shown = false, -- default true\n") &&
               has(kept, "        shape = \"square\", -- default \"round\"\n") &&
               has(kept, "        speed = 0.25, -- default 0.15\n"),
           "what the file sets is kept when it is written afresh, with its default beside it");

    write(file, "return {\n"
                "    shapes = { size = 12, shown = 1, shape = \"oval\", colour = \"red\" },\n"
                "    sizes = { size = 1 },\n"
                "}\n");
    settings::load(file);
    const std::string wrong = text_of(file);
    expect(at_defaults(), "what is wrong in the file is not used");
    expect(
        has(wrong, "size = 12, -- default 2.5; not used, not a number from 0 to 10") &&
            has(wrong, R"(shape = "oval", -- default "round"; not used)") &&
            !has(wrong, "colour") && !has(wrong, "sizes"),
        "a wrong value is kept in the file and said to be wrong, and what is not a setting goes");

    const std::string broken = "return { shapes = { size = 4 }\n";
    write(file, broken);
    settings::load(file);
    expect(at_defaults() && text_of(file) == broken,
           "a file that cannot be run is not used, and is left as it is");
    settings::Given four;
    four.value = 4.0;
    expect(settings::set(kSize, four, true).has_value() && kSize.get() == 4.0F &&
               text_of(file) == broken,
           "a setting kept while the file cannot be run is in force, and the file is left as it "
           "is");

    const std::string looping = "while true do end\nreturn {}\n";
    write(file, looping);
    settings::load(file);
    expect(at_defaults() && text_of(file) == looping,
           "a file that runs too long is stopped, not used, and left as it is");

    write(file, "local big = 3\nreturn { shapes = { size = big * 2 } }\n");
    settings::load(file);
    expect(kSize.get() == 6.0F && has(text_of(file), "        size = 6, -- default 2.5\n"),
           "what the script works out is used, and written as the value it came to");
    settings::Given square;
    square.value = std::string("square");
    expect(!settings::set(kShape, square, true).has_value() &&
               has(text_of(file), "        size = 6, -- default 2.5\n") &&
               has(text_of(file), R"(        shape = "square", -- default "round")"),
           "a setting kept is written to the file, with what the file gave");
    const std::string edited = "return { shapes = { size = 5, shape = \"square\" } }\n";
    write(file, edited);
    expect(settings::set(kSize, four, true).has_value() && text_of(file) == edited,
           "a setting kept after the file has changed, before it is read again, leaves it as it "
           "is");

    // Read again while running: a change is taken, the section says so, and
    // a setting that waits for the next start waits.
    write(file, "return { shapes = { size = 1, count = 2 } }\n");
    settings::load(file);
    const std::uint32_t before = kShapes.changes();
    const std::uint32_t other = kMore.changes();
    write(file, "return { shapes = { size = 7, count = 8 }, more = { speed = 0.15 } }\n");
    settings::reread();
    expect(kSize.get() == 7.0F && kCount.get() == 2.0F && kShapes.changes() == before + 1 &&
               kMore.changes() == other,
           "a change while running is taken, but not by a setting that waits for the next start");
    write(file, "return { shapes = { size = 7, count = 2 }, more = { speed = 2 } }\n");
    settings::reread();
    expect(kSize.get() == 7.0F && kSpeed.get() == 0.15F && kMore.changes() == other,
           "a wrong value while running keeps the one in force");
    write(file, "return {\n");
    settings::reread();
    expect(kSize.get() == 7.0F, "a file that cannot be run while running changes nothing");
    write(file, "return { shapes = { count = 2 } }\n");
    settings::reread();
    expect(kSize.get() == 2.5F && kShapes.changes() == before + 2,
           "a setting taken out of the file while running goes back to its default");
}

int run() {
    // What the settings report on the way, every value refused, is expected
    // here; only what this program says is wanted.
    if (std::freopen("/dev/null", "w", stderr) == nullptr) {
        std::printf("ersatsz-settingscheck: what the settings report is shown\n");
    }
    std::error_code failed;
    const std::filesystem::path folder = std::filesystem::temp_directory_path(failed) /
                                         ("ersatsz-settingscheck-" + std::to_string(getpid()));
    std::filesystem::remove_all(folder, failed);
    std::filesystem::create_directories(folder, failed);
    if (failed) {
        std::printf("FAILED: could not make %s\n", folder.string().c_str());
        return 1;
    }
    check(folder);
    std::filesystem::remove_all(folder, failed);
    std::printf("ersatsz-settingscheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}

} // namespace

int main() {
    try {
        return run();
    } catch (const std::exception& failure) {
        std::printf("FAILED: %s\n", failure.what());
        return 1;
    }
}
