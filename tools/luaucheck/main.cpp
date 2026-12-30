// Checks the game's Luau scripts with Luau's type checker and linter, and with
// rules of its own against misspelt fields and numbers that differ by machine. docs/interface.md
// explains how to run it. The .luaurc in assets is for the kinds, the planner and
// dungeons, and the one in
// assets/interface for the interface.

#include "dungeon/generator.h"
#include "files/files.h"
#include "game/planner.h"
#include "interface/host.h"
#include "interface/settings_script.h"
#include "script/approved_libraries.h"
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
#include <array>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <optional>
#include <print>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr const char* kGame = "assets";
// These must do the same on every machine.
constexpr std::array kSameEverywhere = {
    "assets/kinds/",
    "assets/dungeon/",
    "assets/actions.luau",
    "assets/planner.luau",
    "checks/small_game/kinds/",
    "checks/small_game/dungeon/",
    "checks/small_game/planner.luau",
};
constexpr const char* kInterface = "assets/interface";
// The checks of the game's scripts, with types written by hand.
constexpr const char* kGameChecks = "checks/game";
// The game that the checks of the engine run.
constexpr const char* kSmallGame = "checks/small_game";
constexpr const char* kTests = "tools/luaucheck/checks";

// Each .luaurc has aliases for these files, such as "@host".
std::vector<std::pair<std::filesystem::path, std::string>> make_type_files() {
    const std::filesystem::path game = std::filesystem::path(kGame) / "types";
    const std::filesystem::path interface = std::filesystem::path(kInterface) / "types";
    return {
        {game / "dungeon.luau", std::string(dungeon::get_script_types())},
        {game / "sim.luau", sim::get_script_types()},
        {game / "planner.luau", game::Planner::get_script_types()},
        {interface / "host.luau", interface::write_host_types()},
        {interface / "settings.luau", interface::write_settings_types()},
    };
}

// Finds a required script as the game does.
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
    resolveModule(const Luau::ModuleInfo* /*context*/, Luau::AstExpr* expr,
                  const Luau::TypeCheckLimits& /*limits*/) override {
        const auto* given = expr->as<Luau::AstExprConstantString>();
        if (given == nullptr) {
            return std::nullopt;
        }
        const std::string_view path(given->value.data, given->value.size);
        if (!path.starts_with('@')) {
            return std::nullopt;
        }
        const std::size_t end = std::min(path.find('/'), path.size());
        std::string alias(path.substr(1, end - 1));
        std::ranges::transform(alias, alias.begin(), [](char c) {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        });
        const Luau::Config::AliasInfo* info = config_.aliases.find(alias);
        if (info == nullptr) {
            return std::nullopt;
        }
        std::filesystem::path file = folder_ / info->value;
        if (end < path.size()) {
            file /= path.substr(end + 1);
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

class FixedConfig : public Luau::ConfigResolver {
public:
    explicit FixedConfig(const Luau::Config& config) : config_(config) {}

    [[nodiscard]] const Luau::Config&
    getConfig(const Luau::ModuleName& /*name*/,
              const Luau::TypeCheckLimits& /*limits*/) const override {
        return config_;
    }

private:
    const Luau::Config& config_;
};

void print_problem(const std::string& name, const Luau::Location& at, const char* what,
                   const std::string& message) {
    std::println("{}:{}:{}: {}: {}", name, at.begin.line + 1, at.begin.column + 1, what, message);
}

bool report(const Luau::Frontend& frontend, const std::string& name,
            const Luau::CheckResult& result) {
    bool clean = true;
    for (const Luau::TypeError& error : result.errors) {
        // Scripts are reported on their own, not in each script that requires
        // them.
        if (error.moduleName != name) {
            continue;
        }
        clean = false;
        if (const auto* syntax = Luau::get_if<Luau::SyntaxError>(&error.data)) {
            print_problem(name, error.location, "syntax", syntax->message);
        } else {
            print_problem(
                name, error.location, "type",
                Luau::toString(error, Luau::TypeErrorToStringOptions{frontend.fileResolver}));
        }
    }
    for (const auto* warnings : {&result.lintResult.errors, &result.lintResult.warnings}) {
        for (const Luau::LintWarning& warning : *warnings) {
            clean = false;
            print_problem(name, warning.location, Luau::LintWarning::getName(warning.code),
                          warning.text);
        }
    }
    return clean;
}

// ---- Extra fields ----

// A table may only have the fields its type names, as in TypeScript. Returns
// nullopt for types that could have any field, and those are not checked.
std::optional<std::vector<const Luau::TableType*>> find_tables(Luau::TypeId type) {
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
            return std::nullopt;
        }
    }
    return tables;
}

// Also true if the table takes any string as a key.
bool has_field(const Luau::TableType& table, const std::string& field) {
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

struct ExtraField {
    Luau::Location at;
    std::string field;
    std::string type;
};

class ExtraFieldFinder : public Luau::AstVisitor {
public:
    explicit ExtraFieldFinder(const Luau::Module& module) : module_(module) {}

    bool visit(Luau::AstExprTable* node) override {
        const Luau::TypeId* expected = module_.astExpectedTypes.find(node);
        if (expected == nullptr) {
            return true;
        }
        const std::optional<std::vector<const Luau::TableType*>> tables = find_tables(*expected);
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
            if (std::ranges::none_of(*tables, [&](const Luau::TableType* table) {
                    return has_field(*table, field);
                })) {
                found_.push_back(ExtraField{
                    .at = key->location,
                    .field = field,
                    .type = Luau::toString(*expected),
                });
            }
        }
        return true;
    }

    std::vector<ExtraField> take() {
        return std::move(found_);
    }

private:
    const Luau::Module& module_;
    std::vector<ExtraField> found_;
};

std::vector<ExtraField> find_extra_fields(const Luau::Frontend& frontend, const std::string& name) {
    const Luau::ModulePtr module = frontend.moduleResolver.getModule(name);
    if (!module || module->root == nullptr) {
        return {};
    }
    ExtraFieldFinder fields(*module);
    module->root->visit(&fields);
    return fields.take();
}

bool report_extra_fields(const Luau::Frontend& frontend, const std::string& name) {
    const std::vector<ExtraField> found = find_extra_fields(frontend, name);
    for (const ExtraField& extra : found) {
        print_problem(name, extra.at, "ExtraField",
                      "'" + extra.field + "' is not a field of " + extra.type);
    }
    return found.empty();
}

// ---- Numbers that differ by machine ----

struct Unportable {
    Luau::Location at;
    std::string what;
};

// Finds ^, and functions that the simulation removes from Luau's libraries.
class UnportableFinder : public Luau::AstVisitor {
public:
    bool visit(Luau::AstExprBinary* node) override {
        if (node->op == Luau::AstExprBinary::Pow) {
            found_.push_back({.at = node->location, .what = "^"});
        }
        return true;
    }

    bool visit(Luau::AstStatCompoundAssign* node) override {
        if (node->op == Luau::AstExprBinary::Pow) {
            found_.push_back({.at = node->location, .what = "^"});
        }
        return true;
    }

    bool visit(Luau::AstExprIndexName* node) override {
        const auto* global = node->expr->as<Luau::AstExprGlobal>();
        if (global == nullptr) {
            return true;
        }
        for (const script::ApprovedLibrary& library : script::get_approved_libraries()) {
            if (library.name == global->name.value &&
                std::ranges::find(library.members, node->index.value) == library.members.end()) {
                found_.push_back({
                    .at = node->location,
                    .what = std::string(library.name) + "." + node->index.value,
                });
            }
        }
        return true;
    }

    std::vector<Unportable> take() {
        return std::move(found_);
    }

private:
    std::vector<Unportable> found_;
};

std::vector<Unportable> find_unportable(const Luau::Frontend& frontend, const std::string& name) {
    const Luau::SourceModule* source = frontend.getSourceModule(name);
    if (source == nullptr || source->root == nullptr) {
        return {};
    }
    UnportableFinder finder;
    source->root->visit(&finder);
    return finder.take();
}

bool report_unportable(const Luau::Frontend& frontend, const std::string& name) {
    const std::vector<Unportable> found = find_unportable(frontend, name);
    for (const Unportable& each : found) {
        print_problem(name, each.at, "Unportable",
                      each.what + " is not approved for scripts that must do the same everywhere");
    }
    return found.empty();
}

// Compares a test's problems with the "-- wrong: NAME" marks on its lines.
bool check_marks(const Luau::Frontend& frontend, const std::string& name,
                 const std::string& source) {
    constexpr std::string_view kMark = "-- wrong: ";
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
    for (const ExtraField& extra : find_extra_fields(frontend, name)) {
        reported.emplace(extra.at.begin.line, extra.field);
    }
    for (const Unportable& each : find_unportable(frontend, name)) {
        reported.emplace(each.at.begin.line, each.what);
    }
    bool same = true;
    for (const auto& [at, field] : marked) {
        if (!reported.contains({at, field})) {
            same = false;
            std::println("{}:{}: '{}' was not reported", name, at + 1, field);
        }
    }
    for (const auto& [at, field] : reported) {
        if (!marked.contains({at, field})) {
            same = false;
            std::println("{}:{}: '{}' was reported, but is not marked", name, at + 1, field);
        }
    }
    return same;
}

// Returns the number of tests, and of those that failed.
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

std::vector<std::string> find_scripts(const std::string& folder) {
    std::vector<std::string> scripts;
    for (auto entry = std::filesystem::recursive_directory_iterator(folder);
         entry != std::filesystem::recursive_directory_iterator(); ++entry) {
        const std::string name = entry->path().lexically_normal().generic_string();
        // The interface is checked on its own.
        if (entry->is_directory() && name == kInterface) {
            entry.disable_recursion_pending();
        } else if (entry->is_regular_file() && entry->path().extension() == ".luau") {
            scripts.push_back(name);
        }
    }
    std::ranges::sort(scripts);
    return scripts;
}

struct PartResult {
    std::size_t scripts = 0;
    int failures = 0;
};

PartResult check_part(const std::string& folder) {
    const std::filesystem::path rc = std::filesystem::path(folder) / Luau::kConfigName;
    const std::string rc_name = rc.generic_string();
    const std::optional<std::string> rc_text = files::read(rc);
    if (!rc_text) {
        std::println("FAILED: {} does not exist", rc_name);
        return {.scripts = 0, .failures = 1};
    }
    Luau::Config config;
    Luau::ConfigOptions options;
    options.aliasOptions =
        Luau::ConfigOptions::AliasOptions{.configLocation = rc_name, .overwriteAliases = true};
    if (const std::optional<std::string> wrong = Luau::parseConfig(*rc_text, config, options)) {
        std::println("{}: {}", rc_name, *wrong);
        return {.scripts = 0, .failures = 1};
    }

    Resolver resolver(folder, config);
    FixedConfig configs(config);
    Luau::FrontendOptions frontend_options;
    frontend_options.runLintChecks = true;
    // For the expected types that ExtraFieldFinder reads.
    frontend_options.retainFullTypeGraphs = true;
    Luau::Frontend frontend(Luau::SolverMode::New, &resolver, &configs, frontend_options);
    Luau::registerBuiltinGlobals(frontend, frontend.globals);
    Luau::freeze(frontend.globals.globalTypes);

    PartResult checked;
    for (const std::string& script : find_scripts(folder)) {
        const Luau::CheckResult result = frontend.check(script);
        const bool reported = report(frontend, script, result);
        const bool must_be_portable = std::ranges::any_of(
            kSameEverywhere, [&](const char* part) { return script.starts_with(part); });
        const bool portable = !must_be_portable || report_unportable(frontend, script);
        if (!report_extra_fields(frontend, script) || !reported || !portable) {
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
    // Turns on every finished feature of Luau, as its own analyzer does.
    for (Luau::FValue<bool>* flag = Luau::FValue<bool>::list; flag != nullptr; flag = flag->next) {
        if (std::strncmp(flag->name, "Luau", 4) == 0 &&
            !Luau::isAnalysisFlagExperimental(flag->name)) {
            flag->value = true;
        }
    }

    int failures = 0;
    for (const auto& [path, text] : make_type_files()) {
        if (write && files::read(path) != text) {
            if (files::write(path, text)) {
                std::println("ersatsz-luaucheck: wrote {}", path.generic_string());
            }
        }
        if (files::read(path) != text) {
            ++failures;
            std::println("{}: out of date with the C++; run ersatsz-luaucheck --write",
                         path.generic_string());
        }
    }

    std::size_t scripts = 0;
    for (const char* part : {kGame, kInterface, kGameChecks, kSmallGame}) {
        const PartResult checked = check_part(part);
        scripts += checked.scripts;
        failures += checked.failures;
    }
    if (failures != 0) {
        std::println("ersatsz-luaucheck: problems in {} of {} scripts", failures, scripts);
        return 1;
    }
    std::println(
        "ersatsz-luaucheck: {} scripts without problems, including the checker's own samples",
        scripts);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const bool write = argc > 1 && std::string_view(argv[1]) == "--write";
        if (argc > 2 || (argc == 2 && !write)) {
            std::println("usage: ersatsz-luaucheck [--write]");
            return 2;
        }
        return run(write);
    } catch (const std::exception& failure) {
        // std::println could throw.
        std::fputs("FAILED: ", stdout);
        std::puts(failure.what());
        return 1;
    }
}
