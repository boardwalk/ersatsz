// Checks reading and writing files whole (src/files): that what is written is
// read back byte for byte; that writing again puts the new in place of the
// old; that a file that cannot be written leaves what was there, and nothing
// beside it; that one kept from others can be read by its owner alone; and
// that what is added goes on the end. Works in a folder of its own under the
// system's temporary folder, and takes it away after.

#include "common/check.h"
#include "files/files.h"

#include <array>
#include <filesystem>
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
           "what is written, into a folder that was not there, is read back byte for byte");
    expect(!files::read(folder / "not-there"), "a file that is not there is not read");

    const std::array<std::string_view, 3> parts = {"in ", "three ", "parts"};
    expect(files::write(file, parts) && files::read(file) == "in three parts",
           "what is written again, in parts, is all that is there after");
    expect(!std::filesystem::exists(folder / "deeper" / "file.bin.new"),
           "and nothing is left beside it");

    std::error_code error;
    std::filesystem::create_directories(folder / "a-folder", error);
    expect(!files::write(folder / "a-folder", "over a folder") &&
               std::filesystem::is_directory(folder / "a-folder") &&
               !std::filesystem::exists(folder / "a-folder.new"),
           "what cannot be put in place changes nothing, and leaves nothing beside it");

    const std::filesystem::path kept = folder / "kept.txt";
    expect(files::write(kept, "secret\n", files::Readers::Owner) && files::read(kept) == "secret\n",
           "a file kept from others is written and read back");
#ifndef _WIN32
    const std::filesystem::perms others =
        std::filesystem::perms::group_all | std::filesystem::perms::others_all;
    expect((std::filesystem::status(kept).permissions() & others) == std::filesystem::perms::none,
           "and nobody but its owner may read or write it");
#endif

    const std::filesystem::path log = folder / "more" / "log.txt";
    expect(files::append(log, "first\n") && files::append(log, "second\n") &&
               files::read(log) == "first\nsecond\n",
           "what is added goes on the end, and the file and its folder are made");

    const std::filesystem::path claimed = folder / "claims" / "one.lock";
    bool taken = true;
    std::optional<files::FileLock> claim = files::FileLock::acquire(claimed, taken);
    expect(claim && !taken, "a file that is not there is made and claimed");
    expect(!files::FileLock::acquire(claimed, taken) && taken, "and is claimed only once");
    claim.reset();
    expect(files::FileLock::acquire(claimed, taken) && !taken, "until that is given up");
    expect(!files::FileLock::acquire(folder / "a-folder", taken) && !taken,
           "what cannot be claimed at all is not said to be taken");
    return check::summary("ersatsz-filescheck");
}

} // namespace

int main() {
    return check::guarded(run);
}
