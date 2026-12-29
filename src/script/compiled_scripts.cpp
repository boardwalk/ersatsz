#include "script/compiled_scripts.h"

#include "script/approved_libraries.h"
#include "script/kept_state.h"

#include <format>
#include <optional>

namespace script {

std::string get_file_name(const std::string& path) {
    return path.substr(path.rfind('/') + 1) + ".luau";
}

const CompiledScripts::Result* CompiledScripts::find(const std::string& path,
                                                     const ApprovedLibraries& libraries) const {
    const std::scoped_lock lock(mutex_);
    if (const auto known = results_.find(path); known != results_.end()) {
        return &known->second;
    }
    const auto script = scripts_->find(path);
    if (script == scripts_->end()) {
        return nullptr;
    }
    Result result;
    if (const std::optional<OuterAssignment> found = find_outer_assignment(script->second)) {
        result.error =
            std::format("{}:{}: a function sets {}, a variable from outside it, but scripts may "
                        "keep nothing between calls",
                        get_file_name(path), found->line, found->variable);
    } else {
        const ApprovedLibraries::Bytecode code = libraries.make_bytecode(script->second);
        result.bytecode.assign(code.bytes.get(), code.size);
    }
    return &results_.emplace(path, std::move(result)).first->second;
}

} // namespace script
