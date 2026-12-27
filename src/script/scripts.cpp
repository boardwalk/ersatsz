#include "script/scripts.h"

#include "assets/assets.h"
#include "files/files.h"
#include "logging/logging.h"

#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace script {

namespace {

const logging::Tag kLog("script");

void add_script(Scripts& scripts, const std::filesystem::path& file,
                const std::filesystem::path& game) {
    std::optional<std::string> text = files::read(file);
    if (!text) {
        throw std::runtime_error("could not read the script " + file.string());
    }
    std::filesystem::path name = file.lexically_relative(game);
    scripts.insert_or_assign(name.replace_extension().generic_string(), *std::move(text));
}

} // namespace

void add_scripts(Scripts& scripts, const std::filesystem::path& place) {
    const std::filesystem::path game = place.parent_path();
    if (!std::filesystem::is_directory(place)) {
        add_script(scripts, place, game);
        return;
    }
    for (const auto& entry : std::filesystem::recursive_directory_iterator(place)) {
        if (entry.path().extension() == ".luau") {
            add_script(scripts, entry.path(), game);
        }
    }
}

SharedScripts read_scripts() {
    auto scripts = std::make_shared<Scripts>();
    for (const char* place : {"kinds", "dungeon", "planner.luau"}) {
        add_scripts(*scripts, assets::find(place));
    }
    return scripts;
}

SharedScripts take_new_scripts() {
    const std::optional<std::filesystem::path> trigger = assets::find_bundled("reload");
    if (!trigger) {
        return nullptr;
    }
    SharedScripts scripts = read_scripts();
    std::error_code failed;
    if (!std::filesystem::remove(*trigger, failed)) {
        logging::log_error(kLog, "could not delete {}, so the new scripts are not used",
                           trigger->string());
        return nullptr;
    }
    return scripts;
}

} // namespace script
