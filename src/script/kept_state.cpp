#include "script/kept_state.h"

#include "Luau/Ast.h"
#include "Luau/Parser.h"
#include "lualib.h"

#include <unordered_set>

namespace script {

namespace {

class OuterAssignmentFinder : public Luau::AstVisitor {
public:
    bool visit(Luau::AstStatAssign* node) override {
        for (const Luau::AstExpr* target : node->vars) {
            check_target(*target);
        }
        return true;
    }

    bool visit(Luau::AstStatCompoundAssign* node) override {
        check_target(*node->var);
        return true;
    }

    // `function name() end` sets a variable too, if there is one of that name.
    bool visit(Luau::AstStatFunction* node) override {
        check_target(*node->name);
        return true;
    }

    [[nodiscard]] const std::optional<OuterAssignment>& get_found() const {
        return found_;
    }

private:
    void check_target(const Luau::AstExpr& target) {
        const auto* variable = target.as<Luau::AstExprLocal>();
        if (!found_ && variable != nullptr && variable->upvalue) {
            found_ = {
                .variable = variable->local->name.value,
                .line = target.location.begin.line + 1,
            };
        }
    }

    std::optional<OuterAssignment> found_;
};

bool can_lead_to_table(int type) {
    return type == LUA_TTABLE || type == LUA_TFUNCTION;
}

// Keeps the value at `index` on the stack only if `freeze` has to look at it.
void drop_plain(lua_State* L, int index) {
    if (!can_lead_to_table(lua_type(L, index))) {
        lua_remove(L, index);
    }
}

// Pushes what the value at `index` leads to.
void push_next(lua_State* L, int index) {
    constexpr int kPushed = 2;
    luaL_checkstack(L, kPushed, "freeze");
    if (lua_isfunction(L, index)) {
        for (int i = 1; lua_getupvalue(L, index, i) != nullptr; ++i) {
            drop_plain(L, -1);
            luaL_checkstack(L, kPushed, "freeze");
        }
        return;
    }
    if (lua_getmetatable(L, index) != 0) {
        luaL_checkstack(L, kPushed, "freeze");
    }
    for (int i = 0; (i = lua_rawiter(L, index, i)) >= 0;) {
        drop_plain(L, -2);
        drop_plain(L, -1);
        luaL_checkstack(L, kPushed, "freeze");
    }
}

} // namespace

std::optional<OuterAssignment> find_outer_assignment(std::string_view source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    const Luau::ParseResult parsed =
        Luau::Parser::parse(source.data(), source.size(), names, allocator);
    // The compiler reports syntax errors.
    if (parsed.root == nullptr || !parsed.errors.empty()) {
        return std::nullopt;
    }
    OuterAssignmentFinder finder;
    parsed.root->visit(&finder);
    return finder.get_found();
}

void freeze(lua_State* L) {
    const int first = lua_gettop(L);
    std::unordered_set<const void*> seen;
    // The stack above `first` is the list of what is still to look at.
    for (int at = first; at <= lua_gettop(L); ++at) {
        if (!can_lead_to_table(lua_type(L, at)) || !seen.insert(lua_topointer(L, at)).second) {
            continue;
        }
        if (lua_istable(L, at)) {
            lua_setreadonly(L, at, 1);
        }
        push_next(L, at);
    }
    lua_settop(L, first);
}

} // namespace script
