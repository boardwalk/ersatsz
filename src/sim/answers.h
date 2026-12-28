#pragma once

#include "sim/ids.h"
#include "sim/object.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

namespace sim {

// Remembers what a `get_` function returned for each object, also for several threads
// at once. `Motion` is Values for one that also gets the object's motion.
template <typename T, typename... Motion> class Answers {
public:
    using Function = Answer<T> (Kind::*)(const Values&, const Motion&...) const;

    explicit Answers(Function function) : function_(function) {}

    // Calls the function again only if something that it read has changed. The answer
    // stays until then, also while others ask.
    const T& ask(ObjectId id, const Kind& kind, const Values& values, const Motion&... motion) {
        const std::scoped_lock lock(*mutex_);
        Known& known = known_[id];
        // After a rollback, an id can belong to an object of another kind.
        if (known.kind != &kind || !is_current(known.answer.read_values, values) ||
            !(is_current(known.answer.read_motion, motion) && ...)) {
            known = {.kind = &kind, .answer = std::invoke(function_, kind, values, motion...)};
        }
        known.is_asked = true;
        return known.answer.result;
    }

    // Returns null for an object that nobody asked about.
    [[nodiscard]] const T* find(ObjectId id) const {
        const std::scoped_lock lock(*mutex_);
        const auto found = known_.find(id);
        return found != known_.end() ? &found->second.answer.result : nullptr;
    }

    // Forgets the objects that nobody asked about since the last call.
    void forget_unasked() {
        const std::scoped_lock lock(*mutex_);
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
    // Not in place, so that the answers can be moved.
    std::unique_ptr<std::mutex> mutex_ = std::make_unique<std::mutex>();
    std::map<ObjectId, Known> known_;
};

} // namespace sim
