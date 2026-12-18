// Checks the interface's Luau scripts as Luau's type checker and linter see
// them, as clang-tidy checks the C++: every script in assets/interface, in
// the mode and with the lints its .luaurc says (strict, every lint an
// error), each require resolved as the host resolves it. "@host" and
// "@settings" are the files under assets/interface/types, which say what the
// game gives the scripts; they are written from the C++ that gives it
// (interface::host_types, interface::settings_types) and must match it. The
// toolkit's tests, under tests/interface, are not checked. Run from the
// repository's root.
//
//     ersatsz-luaucheck           check
//     ersatsz-luaucheck --write   write the files under types first

#include "interface/host.h"
#include "interface/settings_script.h"

#include "Luau/BuiltinDefinitions.h"
#include "Luau/Config.h"
#include "Luau/ConfigResolver.h"
#include "Luau/ExperimentalFlags.h"
#include "Luau/FileResolver.h"
#include "Luau/Frontend.h"
#include "Luau/Linter.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr const char* kFolder = "assets/interface";

std::optional<std::string> contents(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// What the scripts are given for each alias the .luaurc has, written from
// the C++ that gives it.
std::vector<std::pair<std::filesystem::path, std::string>> declarations() {
    return {
        {std::filesystem::path(kFolder) / "types" / "host.luau", interface::host_types()},
        {std::filesystem::path(kFolder) / "types" / "settings.luau", interface::settings_types()},
    };
}

// Finds what a script requires as the host does: "./NAME" is NAME.luau
// beside it, and "@ALIAS" the path the .luaurc gives the alias.
class Resolver : public Luau::FileResolver {
public:
    explicit Resolver(const Luau::Config& config) : config_(config) {}

    std::optional<Luau::SourceCode> readSource(const Luau::ModuleName& name) override {
        std::optional<std::string> source = contents(name);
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
            file = std::filesystem::path(kFolder) / info->value;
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
        if (write && contents(path) != text) {
            std::filesystem::create_directories(path.parent_path());
            std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
            std::printf("ersatsz-luaucheck: wrote %s\n", path.generic_string().c_str());
        }
        if (contents(path) != text) {
            ++failures;
            std::printf("%s: not what the C++ gives the scripts; run ersatsz-luaucheck --write\n",
                        path.generic_string().c_str());
        }
    }

    const std::filesystem::path rc = std::filesystem::path(kFolder) / Luau::kConfigName;
    const std::optional<std::string> rc_text = contents(rc);
    if (!rc_text) {
        std::printf("FAILED: there is no %s\n", rc.generic_string().c_str());
        return 1;
    }
    Luau::Config config;
    const std::string rc_name = rc.generic_string();
    Luau::ConfigOptions options;
    options.aliasOptions =
        Luau::ConfigOptions::AliasOptions{.configLocation = rc_name, .overwriteAliases = true};
    if (const std::optional<std::string> wrong = Luau::parseConfig(*rc_text, config, options)) {
        std::printf("%s: %s\n", rc_name.c_str(), wrong->c_str());
        return 1;
    }

    Resolver resolver(config);
    Configs configs(config);
    Luau::FrontendOptions frontend_options;
    frontend_options.runLintChecks = true;
    Luau::Frontend frontend(Luau::SolverMode::New, &resolver, &configs, frontend_options);
    Luau::registerBuiltinGlobals(frontend, frontend.globals);
    Luau::freeze(frontend.globals.globalTypes);

    std::vector<std::string> scripts;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(kFolder)) {
        if (entry.is_regular_file() && entry.path().extension() == ".luau") {
            scripts.push_back(entry.path().lexically_normal().generic_string());
        }
    }
    std::ranges::sort(scripts);
    for (const std::string& script : scripts) {
        const Luau::CheckResult result = frontend.check(script);
        if (!report(frontend, script, result)) {
            ++failures;
        }
    }
    if (failures != 0) {
        std::printf("ersatsz-luaucheck: problems in %d of %zu scripts\n", failures, scripts.size());
        return 1;
    }
    std::printf("ersatsz-luaucheck: %zu scripts clean\n", scripts.size());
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
