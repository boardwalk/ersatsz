#pragma once

#include "sim/ids.h"
#include "sim/object.h"

#include <functional>
#include <map>
#include <utility>

namespace sim {

// Remembers what one `get_` function of the kinds returned for each object, and
// calls it again only if a value that it read has changed.
template <typename T> class Answers {
public:
    using Function = Answer<T> (Kind::*)(const Values&) const;

    explicit Answers(Function function) : function_(function) {}

    const T& ask(ObjectId id, const Kind& kind, const Values& values) {
        Known& known = known_[id];
        // After a rollback, an id can belong to an object of another kind.
        if (known.kind != &kind || !is_current(known.answer.read_values, values)) {
            known = {.kind = &kind, .answer = std::invoke(function_, kind, values)};
        }
        known.is_asked = true;
        return known.answer.result;
    }

    // Returns null for an object that nobody asked about.
    [[nodiscard]] const T* find(ObjectId id) const {
        const auto found = known_.find(id);
        return found != known_.end() ? &found->second.answer.result : nullptr;
    }

    // Forgets the objects that nobody asked about since the last call.
    void forget_unasked() {
        std::erase_if(known_,
                      [](auto& each) { return !std::exchange(each.second.is_asked, false); });
    }

private:
    struct Known {
        const Kind* kind = nullptr;
        Answer<T> answer = {};
        bool is_asked = false;
    };
    Function function_;
    std::map<ObjectId, Known> known_;
};

} // namespace sim
