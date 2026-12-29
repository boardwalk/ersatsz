// Checks reading and writing whole files (src/files).

#include "common/check.h"
#include "files/files.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using check::expect;

int run() {
    const check::Folder folder("filescheck");
    const std::filesystem::path file = folder / "deeper" / "file.bin";

    std::string bytes = "one\ntwo\r\n";
    bytes.push_back('\0');
    bytes += "\xff after";
    expect(files::write(file, bytes) && files::read(file) == bytes,
           "a file written to a new folder is read back unchanged");
    expect(!files::read(folder / "not-there"), "a missing file is not read");

    const std::string large(1'000'000, 'x');
    expect(files::write(file, large) && files::read(file) == large && files::write(file, "") &&
               files::read(file) == "",
           "a large file and an empty one are read whole");
#ifdef __linux__
    expect(files::read("/proc/self/status").value_or("").contains("Pid:"),
           "a file that does not tell its size is read");
#endif

    const std::array<std::string_view, 3> parts = {"in ", "three ", "parts"};
    expect(files::write(file, parts) && files::read(file) == "in three parts",
           "a file written in parts replaces the old contents");
    expect(!std::filesystem::exists(folder / "deeper" / "file.bin.new"),
           "writing leaves no temporary file");

    std::error_code error;
    std::filesystem::create_directories(folder / "a-folder", error);
    expect(!files::write(folder / "a-folder", "over a folder") &&
               std::filesystem::is_directory(folder / "a-folder") &&
               !std::filesystem::exists(folder / "a-folder.new"),
           "a failed write changes nothing and leaves no temporary file");

    const std::filesystem::path kept = folder / "kept.txt";
    expect(files::write(kept, "secret\n", files::Readers::Owner) && files::read(kept) == "secret\n",
           "a private file is written and read back");
#ifndef _WIN32
    const std::filesystem::perms others =
        std::filesystem::perms::group_all | std::filesystem::perms::others_all;
    expect((std::filesystem::status(kept).permissions() & others) == std::filesystem::perms::none,
           "only the owner can read or write a private file");

    // Left by a crash, and already open in another program.
    expect(files::write(folder / "kept.txt.new", ""), "a leftover file is written");
    std::ifstream reader(folder / "kept.txt.new", std::ios::binary);
    expect(reader.is_open() && files::write(kept, "secret\n", files::Readers::Owner) &&
               reader.peek() == std::ifstream::traits_type::eof(),
           "a program with the leftover file open cannot read what is written");
#endif

    const std::filesystem::path log = folder / "more" / "log.txt";
    expect(files::append(log, "first\n") && files::append(log, "second\n") &&
               files::read(log) == "first\nsecond\n",
           "appending adds to the end, and creates the file and its folder if needed");

    const std::filesystem::path claimed = folder / "claims" / "one.lock";
    bool taken = true;
    std::optional<files::FileLock> claim = files::FileLock::acquire(claimed, taken);
    expect(claim && !taken, "locking a missing file creates it");
    expect(!files::FileLock::acquire(claimed, taken) && taken,
           "a locked file cannot be locked again");
    claim.reset();
    expect(files::FileLock::acquire(claimed, taken) && !taken,
           "a file can be locked again after it is released");
    expect(!files::FileLock::acquire(folder / "a-folder", taken) && !taken,
           "a file that cannot be locked at all is not reported as taken");
    return check::print_summary("ersatsz-filescheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
