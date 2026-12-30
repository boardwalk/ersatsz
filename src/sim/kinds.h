#pragma once

#include "script/scripts.h"
#include "sim/answers.h"
#include "sim/object.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sim {

// The rules of all kinds, with their answers about objects. New scripts make new Kinds, so
// no answer outlives the script that gave it.
struct Kinds {
    std::map<std::string, std::unique_ptr<Kind>, std::less<>> by_name;
    // The host counts the sets of scripts that it has used. Clients use its numbers.
    script::Version version;

    // Whoever asks one of these for its objects also makes it forget the others.
    Answers<std::optional<float>> use_reaches{&Kind::get_use_reach};
    Answers<std::optional<BodyDescription>> bodies{&Kind::get_body};
    Answers<std::optional<Look>> looks{&Kind::get_look};
    Answers<std::vector<Animation>, Values> animations{&Kind::get_animations};
};
using SharedKinds = std::shared_ptr<Kinds>;

} // namespace sim
