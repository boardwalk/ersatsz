// Checks the game's Luau scripts as Luau's type checker and linter see
// them, as clang-tidy checks the C++: every script under assets, in the mode
// and with the lints the .luaurc of its part says (strict, every lint an
// error), each require resolved as the game resolves it. There are two
// parts, each with its own .luaurc: the interface's scripts, in
// assets/interface, and all the rest, which are the kinds of object and the
// planner. An alias ("@host", "@sim") is a file under the part's types
// folder, which says what the game gives the scripts; they are written from
// the C++ that gives it (declarations, below) and must match it. The
// toolkit's tests, under checks/interface, are not checked. Run from the
// repository's root.
//
// Luau lets a table carry fields its type does not name; the checker adds
// a rule of its own against that (see ExtraFields), which the scripts under
// tools/luaucheck/checks check: each line of one that ends in a comment "extra:"
// and a field's name must be reported for that field, and no other line.
//
//     ersatsz-luaucheck           check
//     ersatsz-luaucheck --write   write the files under types first

#include "files/files.h"
#include "game/planner.h"
#include "interface/host.h"
#include "interface/settings_script.h"
#include "sim/scripts.h"

#include "Luau/Ast.h"
#include "Luau/BuiltinDefinitions.h"
#include "Luau/Config.h"
#include "Luau/ConfigResolver.h"
#include "Luau/ExperimentalFlags.h"
#include "Luau/FileResolver.h"
#include "Luau/Frontend.h"
#include "Luau/Linter.h"
#include "Luau/Module.h"
#include "Luau/ToString.h"
#include "Luau/Type.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

// The parts the scripts are in, each with a .luaurc of its own. What is in
// the interface's folder is no part of the other.
constexpr const char* kGame = "assets";
constexpr const char* kInterface = "assets/interface";
constexpr const char* kTests = "tools/luaucheck/checks";

// What the scripts are given for each alias the .luaurcs have, written from
// the C++ that gives it.
std::vector<std::pair<std::filesystem::path, std::string>> declarations() {
    const std::filesystem::path game = std::filesystem::path(kGame) / "types";
    const std::filesystem::path interface = std::filesystem::path(kInterface) / "types";
    return {
        {game / "sim.luau", sim::get_script_types()},
        {game / "planner.luau", game::Planner::get_script_types()},
        {interface / "host.luau", interface::write_host_types()},
        {interface / "settings.luau", interface::write_settings_types()},
    };
}

// Finds what a script requires as the host does: "./NAME" is NAME.luau
// beside it, and "@ALIAS" the path the .luaurc gives the alias.
class Resolver : public Luau::FileResolver {
public:
    Resolver(std::filesystem::path folder, const Luau::Config& config)
        : folder_(std::move(folder)), config_(config) {}

    std::optional<Luau::SourceCode> readSource(const Luau::ModuleName& name) override {
        std::optional<std::string> source = files::read(name);
        if (!source) {
            return std::nullopt;
        }
        return Luau::SourceCode{.source = std::move(*source), .type = Luau::SourceCode::Module};
    }

    std::optional<Luau::ModuleInfo>
    resolveModule(const Luau::ModuleInfo* context, Luau::AstExpr* expr,
                  const Luau::TypeCheckLimits& /*limits*/) override {
        const auto* given = expr->as<Luau::AstExprConstantString>();
        if (given == nullptr || context == nullptr) {
            return std::nullopt;
        }
        const std::string_view path(given->value.data, given->value.size);
        std::filesystem::path file;
        if (path.starts_with('@')) {
            std::string alias(path.substr(1));
            std::ranges::transform(alias, alias.begin(), [](char c) {
                return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            });
            const Luau::Config::AliasInfo* info = config_.aliases.find(alias);
            if (info == nullptr) {
                return std::nullopt;
            }
            file = folder_ / info->value;
        } else if (path.starts_with("./")) {
            file = std::filesystem::path(context->name).parent_path() / path.substr(2);
        } else {
            return std::nullopt;
        }
        file += ".luau";
        file = file.lexically_normal();
        if (!std::filesystem::is_regular_file(file)) {
            return std::nullopt;
        }
        return Luau::ModuleInfo{.name = file.generic_string(), .optional = false};
    }

private:
    std::filesystem::path folder_;
    const Luau::Config& config_;
};

class Configs : public Luau::ConfigResolver {
public:
    explicit Configs(const Luau::Config& config) : config_(config) {}

    [[nodiscard]] const Luau::Config&
    getConfig(const Luau::ModuleName& /*name*/,
              const Luau::TypeCheckLimits& /*limits*/) const override {
        return config_;
    }

private:
    const Luau::Config& config_;
};

void say(const std::string& name, const Luau::Location& at, const char* what,
         const std::string& message) {
    std::printf("%s:%u:%u: %s: %s\n", name.c_str(), at.begin.line + 1, at.begin.column + 1, what,
                message.c_str());
}

// Whether a script's types and lints are clean, saying what is wrong if not.
bool report(const Luau::Frontend& frontend, const std::string& name,
            const Luau::CheckResult& result) {
    bool clean = true;
    for (const Luau::TypeError& error : result.errors) {
        // Each script is reported on its own, not in each that requires it.
        if (error.moduleName != name) {
            continue;
        }
        clean = false;
        if (const auto* syntax = Luau::get_if<Luau::SyntaxError>(&error.data)) {
            say(name, error.location, "syntax", syntax->message);
        } else {
            say(name, error.location, "type",
                Luau::toString(error, Luau::TypeErrorToStringOptions{frontend.fileResolver}));
        }
    }
    for (const auto* warnings : {&result.lintResult.errors, &result.lintResult.warnings}) {
        for (const Luau::LintWarning& warning : *warnings) {
            clean = false;
            say(name, warning.location, Luau::LintWarning::getName(warning.code), warning.text);
        }
    }
    return clean;
}

// ---- Extra fields ----
//
// Luau lets a table carry fields its type does not name, so a misspelt
// field in a table written in place (ui.button({ on_clik = ... })) checks
// clean. This is TypeScript's rule for object literals, which Luau lacks:
// a table written where a table type is expected may have only the fields
// that type names, unless the type takes any string key. Where the type
// expected could be one of several tables, a field any of them names is
// allowed; where it could be anything else that takes fields (any, unknown,
// a type not yet known), the table is not checked.

// The tables a type could be, or nullopt if it could be something whose
// fields cannot be told.
std::optional<std::vector<const Luau::TableType*>> tables_of(Luau::TypeId type) {
    std::vector<const Luau::TableType*> tables;
    std::vector<Luau::TypeId> left{type};
    while (!left.empty()) {
        const Luau::TypeId part = Luau::follow(left.back());
        left.pop_back();
        if (const auto* table = Luau::get<Luau::TableType>(part)) {
            tables.push_back(table);
        } else if (const auto* meta = Luau::get<Luau::MetatableType>(part)) {
            left.push_back(meta->table);
        } else if (const auto* either = Luau::get<Luau::UnionType>(part)) {
            left.insert(left.end(), either->options.begin(), either->options.end());
        } else if (const auto* both = Luau::get<Luau::IntersectionType>(part)) {
            left.insert(left.end(), both->parts.begin(), both->parts.end());
        } else if (Luau::get<Luau::PrimitiveType>(part) == nullptr &&
                   Luau::get<Luau::SingletonType>(part) == nullptr &&
                   Luau::get<Luau::FunctionType>(part) == nullptr) {
            // Neither a table nor something a table cannot be.
            return std::nullopt;
        }
    }
    return tables;
}

// Whether a table type takes a field by name: it names it, or it takes
// keys of a type that is not only numbers.
bool takes(const Luau::TableType& table, const std::string& field) {
    if (table.props.contains(field)) {
        return true;
    }
    if (!table.indexer) {
        return false;
    }
    const Luau::TypeId key = Luau::follow(table.indexer->indexType);
    const auto* primitive = Luau::get<Luau::PrimitiveType>(key);
    return primitive == nullptr || primitive->type != Luau::PrimitiveType::Number;
}

// A field a table written in place has that its type does not name.
struct Extra {
    Luau::Location at;
    std::string field;
    std::string type;
};

class ExtraFields : public Luau::AstVisitor {
public:
    explicit ExtraFields(const Luau::Module& module) : module_(module) {}

    bool visit(Luau::AstExprTable* node) override {
        const Luau::TypeId* expected = module_.astExpectedTypes.find(node);
        if (expected == nullptr) {
            return true;
        }
        const std::optional<std::vector<const Luau::TableType*>> tables = tables_of(*expected);
        if (!tables || tables->empty()) {
            return true;
        }
        for (const Luau::AstExprTable::Item& item : node->items) {
            const auto* key =
                item.key == nullptr ? nullptr : item.key->as<Luau::AstExprConstantString>();
            if (key == nullptr) {
                continue;
            }
            const std::string field(key->value.data, key->value.size);
            if (std::ranges::none_of(
                    *tables, [&](const Luau::TableType* table) { return takes(*table, field); })) {
                found_.push_back(
                    Extra{.at = key->location, .field = field, .type = Luau::toString(*expected)});
            }
        }
        return true;
    }

    std::vector<Extra> take() {
        return std::move(found_);
    }

private:
    const Luau::Module& module_;
    std::vector<Extra> found_;
};

std::vector<Extra> extra_fields(const Luau::Frontend& frontend, const std::string& name) {
    const Luau::ModulePtr module = frontend.moduleResolver.getModule(name);
    if (!module || module->root == nullptr) {
        return {};
    }
    ExtraFields fields(*module);
    module->root->visit(&fields);
    return fields.take();
}

// Whether a script's tables written in place have only the fields their
// types name, saying which do not if not.
bool report_extra_fields(const Luau::Frontend& frontend, const std::string& name) {
    const std::vector<Extra> found = extra_fields(frontend, name);
    for (const Extra& extra : found) {
        say(name, extra.at, "ExtraField", "'" + extra.field + "' is not a field of " + extra.type);
    }
    return found.empty();
}

// Whether a script of the rule's own checks has reported what its marks
// say, and only that, saying what differs if not.
bool check_marks(const Luau::Frontend& frontend, const std::string& name,
                 const std::string& source) {
    constexpr std::string_view kMark = "-- extra: ";
    std::set<std::pair<unsigned, std::string>> marked;
    unsigned line = 0;
    for (std::size_t at = 0; at <= source.size(); ++line) {
        std::size_t end = source.find('\n', at);
        end = end == std::string::npos ? source.size() : end;
        const std::string_view text(source.data() + at, end - at);
        if (const std::size_t mark = text.find(kMark); mark != std::string_view::npos) {
            marked.emplace(line, std::string(text.substr(mark + kMark.size())));
        }
        at = end + 1;
    }
    std::set<std::pair<unsigned, std::string>> reported;
    for (const Extra& extra : extra_fields(frontend, name)) {
        reported.emplace(extra.at.begin.line, extra.field);
    }
    bool same = true;
    for (const auto& [at, field] : marked) {
        if (!reported.contains({at, field})) {
            same = false;
            std::printf("%s:%u: '%s' was not reported\n", name.c_str(), at + 1, field.c_str());
        }
    }
    for (const auto& [at, field] : reported) {
        if (!marked.contains({at, field})) {
            same = false;
            std::printf("%s:%u: '%s' was reported, unmarked\n", name.c_str(), at + 1,
                        field.c_str());
        }
    }
    return same;
}

// Checks the scripts that check ExtraFields: how many there are, and in how
// many it is not as their marks say.
std::pair<std::size_t, int> check_tests(Luau::Frontend& frontend) {
    std::size_t tests = 0;
    int failures = 0;
    for (const auto& entry : std::filesystem::directory_iterator(kTests)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".luau") {
            continue;
        }
        const std::string test = entry.path().lexically_normal().generic_string();
        ++tests;
        const Luau::CheckResult result = frontend.check(test);
        const bool reported = report(frontend, test, result);
        if (!check_marks(frontend, test, files::read(test).value_or("")) || !reported) {
            ++failures;
        }
    }
    return {tests, failures};
}

// The scripts of a part, in the order of their names.
std::vector<std::string> scripts_of(const std::string& folder) {
    std::vector<std::string> scripts;
    for (auto entry = std::filesystem::recursive_directory_iterator(folder);
         entry != std::filesystem::recursive_directory_iterator(); ++entry) {
        const std::string name = entry->path().lexically_normal().generic_string();
        if (entry->is_directory() && name == kInterface) {
            entry.disable_recursion_pending();
        } else if (entry->is_regular_file() && entry->path().extension() == ".luau") {
            scripts.push_back(name);
        }
    }
    std::ranges::sort(scripts);
    return scripts;
}

// How many scripts were checked, and in how many there was something wrong.
struct Checked {
    std::size_t scripts = 0;
    int failures = 0;
};

// Checks the scripts of a part, and with the interface's, the checker's own
// tests, which are of no part.
Checked check_part(const std::string& folder) {
    const std::filesystem::path rc = std::filesystem::path(folder) / Luau::kConfigName;
    const std::string rc_name = rc.generic_string();
    const std::optional<std::string> rc_text = files::read(rc);
    if (!rc_text) {
        std::printf("FAILED: there is no %s\n", rc_name.c_str());
        return {.scripts = 0, .failures = 1};
    }
    Luau::Config config;
    Luau::ConfigOptions options;
    options.aliasOptions =
        Luau::ConfigOptions::AliasOptions{.configLocation = rc_name, .overwriteAliases = true};
    if (const std::optional<std::string> wrong = Luau::parseConfig(*rc_text, config, options)) {
        std::printf("%s: %s\n", rc_name.c_str(), wrong->c_str());
        return {.scripts = 0, .failures = 1};
    }

    Resolver resolver(folder, config);
    Configs configs(config);
    Luau::FrontendOptions frontend_options;
    frontend_options.runLintChecks = true;
    // The types the checker expected of each expression, for ExtraFields.
    frontend_options.retainFullTypeGraphs = true;
    Luau::Frontend frontend(Luau::SolverMode::New, &resolver, &configs, frontend_options);
    Luau::registerBuiltinGlobals(frontend, frontend.globals);
    Luau::freeze(frontend.globals.globalTypes);

    Checked checked;
    for (const std::string& script : scripts_of(folder)) {
        const Luau::CheckResult result = frontend.check(script);
        const bool reported = report(frontend, script, result);
        if (!report_extra_fields(frontend, script) || !reported) {
            ++checked.failures;
        }
        ++checked.scripts;
    }
    if (folder == kInterface) {
        const auto [tests, failed] = check_tests(frontend);
        checked.scripts += tests;
        checked.failures += failed;
    }
    return checked;
}

int run(bool write) {
    // Every finished rollout of Luau's, as its own analyzer and editors have.
    for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag != nullptr; flag = flag->next) {
        if (std::strncmp(flag->name, "Luau", 4) == 0 &&
            !Luau::isAnalysisFlagExperimental(flag->name)) {
            flag->value = true;
        }
    }

    int failures = 0;
    for (const auto& [path, text] : declarations()) {
        if (write && files::read(path) != text) {
            if (files::write(path, text)) {
                std::printf("ersatsz-luaucheck: wrote %s\n", path.generic_string().c_str());
            }
        }
        if (files::read(path) != text) {
            ++failures;
            std::printf("%s: not what the C++ gives the scripts; run ersatsz-luaucheck --write\n",
                        path.generic_string().c_str());
        }
    }

    std::size_t scripts = 0;
    for (const char* part : {kGame, kInterface}) {
        const Checked checked = check_part(part);
        scripts += checked.scripts;
        failures += checked.failures;
    }
    if (failures != 0) {
        std::printf("ersatsz-luaucheck: problems in %d of %zu scripts\n", failures, scripts);
        return 1;
    }
    std::printf("ersatsz-luaucheck: %zu scripts clean, the checker's own among them\n", scripts);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const bool write = argc > 1 && std::string_view(argv[1]) == "--write";
        if (argc > 2 || (argc == 2 && !write)) {
            std::printf("usage: ersatsz-luaucheck [--write]\n");
            return 2;
        }
        return run(write);
    } catch (const std::exception& failure) {
        std::printf("FAILED: %s\n", failure.what());
        return 1;
    }
}
