// Checks the settings file: that it is created with the defaults, that its
// values are used and kept, that mistakes are reported and left alone, and that
// a change is taken while the client runs.

#include "common/check.h"
#include "files/files.h"
#include "settings/settings.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>

namespace {

enum class Shape : std::uint8_t { Round, Square };

const settings::Section kShapes("shapes", "Settings to check with.");
const settings::Number kSize(kShapes, "size", 2.5F, 0.0F, 10.0F, "how big");
const settings::Boolean kShown(kShapes, "shown", true, "whether it is shown");
const settings::Choice<Shape> kShape(kShapes, "shape", Shape::Round,
                                     {{"round", Shape::Round}, {"square", Shape::Square}},
                                     "what it looks like");
const settings::Number kCount(kShapes, "count", 3.0F, 1.0F, 9.0F, "how many",
                              settings::Reload::AtStart);

const settings::Section kMore("more", "Another section,\nwith two lines of help.");
const settings::Number kSpeed(kMore, "speed", 0.15F, 0.0F, 1.0F, "how quick");

using check::expect;

std::string read_file(const std::filesystem::path& path) {
    return files::read(path).value_or("");
}

void write(const std::filesystem::path& path, const std::string& text) {
    expect(files::write(path, text), "a file is written");
}

bool has_text(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

bool has_defaults() {
    return kSize.get() == 2.5F && kShown.get() && kShape.get() == Shape::Round &&
           kCount.get() == 3.0F && kSpeed.get() == 0.15F;
}

void check_file(const std::filesystem::path& folder) {
    const std::filesystem::path file = folder / "settings.luau";

    settings::load(std::nullopt);
    expect(has_defaults() && !std::filesystem::exists(file),
           "with no file, every setting is at its default and nothing is written");

    settings::load(file);
    const std::string fresh = read_file(file);
    expect(has_defaults() && has_text(fresh, "-- size = 2.5,") &&
               has_text(fresh, "-- speed = 0.15,") && has_text(fresh, "-- shape = \"round\",") &&
               has_text(fresh, "-- shown = true,") && has_text(fresh, "-- how many (at start)") &&
               has_text(fresh, "    -- with two lines of help."),
           "a missing file is written, every setting described and commented out at its default");
    settings::load(file);
    expect(has_defaults() && read_file(file) == fresh,
           "the file written with the defaults reads back as the defaults, and is left as it is");

    write(file, "return {\n"
                "    shapes = { size = 4, shown = false, shape = \"square\", count = 5 },\n"
                "    more = { speed = 0.25 },\n"
                "}\n");
    settings::load(file);
    const std::string kept = read_file(file);
    expect(kSize.get() == 4.0F && !kShown.get() && kShape.get() == Shape::Square &&
               kCount.get() == 5.0F && kSpeed.get() == 0.25F,
           "what the file sets is used");
    expect(has_text(kept, "        size = 4, -- default 2.5\n") &&
               has_text(kept, "        shown = false, -- default true\n") &&
               has_text(kept, "        shape = \"square\", -- default \"round\"\n") &&
               has_text(kept, "        speed = 0.25, -- default 0.15\n"),
           "what the file sets is kept when it is written afresh, with its default beside it");

    write(file, "return {\n"
                "    shapes = { size = 12, shown = 1, shape = \"oval\", colour = \"red\" },\n"
                "    sizes = { size = 1 },\n"
                "}\n");
    settings::load(file);
    const std::string wrong = read_file(file);
    expect(has_defaults(), "what is wrong in the file is not used");
    expect(
        has_text(wrong, "size = 12, -- default 2.5; not used, not a number from 0 to 10") &&
            has_text(wrong, R"(shape = "oval", -- default "round"; not used)") &&
            !has_text(wrong, "colour") && !has_text(wrong, "sizes"),
        "a wrong value is kept in the file and said to be wrong, and what is not a setting goes");

    const std::string broken = "return { shapes = { size = 4 }\n";
    write(file, broken);
    settings::load(file);
    expect(has_defaults() && read_file(file) == broken,
           "a file that cannot be run is not used, and is left as it is");
    settings::Value four;
    four.content = 4.0;
    expect(settings::set(kSize, four, true).has_value() && kSize.get() == 4.0F &&
               read_file(file) == broken,
           "a setting kept while the file cannot be run is in force, and the file is left as it "
           "is");

    const std::string looping = "while true do end\nreturn {}\n";
    write(file, looping);
    settings::load(file);
    expect(has_defaults() && read_file(file) == looping,
           "a file that runs too long is stopped, not used, and left as it is");

    write(file, "local big = 3\nreturn { shapes = { size = big * 2 } }\n");
    settings::load(file);
    expect(kSize.get() == 6.0F && has_text(read_file(file), "        size = 6, -- default 2.5\n"),
           "what the script works out is used, and written as the value it came to");
    settings::Value square;
    square.content = std::string("square");
    expect(!settings::set(kShape, square, true).has_value() &&
               has_text(read_file(file), "        size = 6, -- default 2.5\n") &&
               has_text(read_file(file), R"(        shape = "square", -- default "round")"),
           "a setting kept is written to the file, with what the file gave");
    const std::string edited = "return { shapes = { size = 5, shape = \"square\" } }\n";
    write(file, edited);
    expect(settings::set(kSize, four, true).has_value() && read_file(file) == edited,
           "a setting kept after the file has changed, before it is read again, leaves it as it "
           "is");

    // Reread while running. `count` only changes at the next start.
    write(file, "return { shapes = { size = 1, count = 2 } }\n");
    settings::load(file);
    const std::uint32_t before = kShapes.count_changes();
    const std::uint32_t other = kMore.count_changes();
    write(file, "return { shapes = { size = 7, count = 8 }, more = { speed = 0.15 } }\n");
    settings::reload();
    expect(kSize.get() == 7.0F && kCount.get() == 2.0F && kShapes.count_changes() == before + 1 &&
               kMore.count_changes() == other,
           "a change while running is taken, but not by a setting that waits for the next start");
    write(file, "return { shapes = { size = 7, count = 2 }, more = { speed = 2 } }\n");
    settings::reload();
    expect(kSize.get() == 7.0F && kSpeed.get() == 0.15F && kMore.count_changes() == other,
           "a wrong value while running keeps the one in force");
    write(file, "return {\n");
    settings::reload();
    expect(kSize.get() == 7.0F, "a file that cannot be run while running changes nothing");
    write(file, "return { shapes = { count = 2 } }\n");
    settings::reload();
    expect(kSize.get() == 2.5F && kShapes.count_changes() == before + 2,
           "a setting taken out of the file while running goes back to its default");
}

int run() {
    // The refused values are reported on stderr, which is expected here.
    if (std::freopen("/dev/null", "w", stderr) == nullptr) {
        std::printf("ersatsz-settingscheck: what the settings report is shown\n");
    }
    const check::Folder folder("settingscheck");
    check_file(folder.get_path());
    return check::print_summary("ersatsz-settingscheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
