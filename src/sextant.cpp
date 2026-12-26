#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

class SextantError : public std::runtime_error {
public:
    explicit SextantError(const std::string &message)
        : std::runtime_error(message) {}
};

using EnvLookup = std::function<std::string(const char *)>;

static constexpr char usageText[] =
    "Usage: sextant <command>\n"
    "\n"
    "Commands:\n"
    "  plan    Determine CI tier and selected subprojects\n";

static int failWithUsage(std::ostream &err,
                         const std::string &message = std::string()) {
    if (!message.empty()) {
        err << "sextant: " << message << "\n";
    }
    err << usageText;
    return 1;
}

static std::string jsonQuote(const std::string &value) noexcept {
    std::string result = "\"";
    for (const unsigned char ch : value) {
        switch (ch) {
        case '"':
            result += "\\\"";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\b':
            result += "\\b";
            break;
        case '\f':
            result += "\\f";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\r':
            result += "\\r";
            break;
        case '\t':
            result += "\\t";
            break;
        default:
            if (ch < 0x20) {
                char escaped[8];
                std::snprintf(escaped, sizeof(escaped), "\\u%04x", ch);
                result += escaped;
            } else {
                result.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    result.push_back('"');
    return result;
}

static std::string envValue(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

static bool isFile(const fs::path &path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}

static std::vector<std::string> discoverSubprojects(const fs::path &root) {
    std::vector<std::string> subprojects;
    std::error_code error;
    const fs::directory_iterator iterator(root, error);
    if (error) {
        return subprojects;
    }
    for (const fs::directory_entry &entry : iterator) {
        std::error_code typeError;
        if (!entry.is_directory(typeError)) {
            continue;
        }
        if (isFile(entry.path() / "test" / "tier1.sh")) {
            subprojects.push_back(entry.path().filename().string());
        }
    }
    return subprojects;
}

static int computeLevel(const std::string &event,
                        const std::string &baseRef,
                        const std::string &inputLevel) {
    if (event == "release") {
        return 5;
    }
    if (event == "workflow_dispatch") {
        std::string raw = inputLevel;
        if (raw.empty()) {
            raw = "5";
        }
        if (raw.size() != 1 || raw[0] < '1' || raw[0] > '5') {
            throw SextantError("invalid workflow_dispatch level: " +
                               jsonQuote(raw));
        }
        return raw[0] - '0';
    }
    if (event == "pull_request") {
        if (baseRef == "develop") {
            return 3;
        }
        if (baseRef == "master") {
            return 4;
        }
        return 2;
    }
    throw SextantError("unsupported workflow event: " + jsonQuote(event));
}

static std::vector<std::string>
selectAllSubprojects(const fs::path &root) {
    std::vector<std::string> subprojects = discoverSubprojects(root);
    if (subprojects.empty()) {
        throw SextantError(
            "no subprojects discovered (expected ./<name>/test/tier1.sh)");
    }
    return subprojects;
}

static std::vector<std::string>
routePullRequest(std::istream &input, const fs::path &root,
                 std::ostream &err) {
    std::vector<std::string> targets;
    std::string lastSubproject;
    bool sawLine = false;
    std::string changedPath;
    while (std::getline(input, changedPath)) {
        if (!changedPath.empty() && changedPath.back() == '\r') {
            changedPath.pop_back();
        }
        if (changedPath.empty()) {
            continue;
        }
        sawLine = true;
        const size_t slash = changedPath.find('/');
        if (slash == std::string::npos || slash == 0) {
            err << "sextant: " << changedPath
                << ": not under a subproject directory; selecting all "
                   "subprojects\n";
            return selectAllSubprojects(root);
        }
        const std::string candidate = changedPath.substr(0, slash);
        if (candidate == lastSubproject || candidate == "lib") {
            continue;
        }
        if (isFile(root / candidate / "test" / "tier1.sh")) {
            targets.push_back(candidate);
            lastSubproject = candidate;
        } else {
            err << "sextant: " << changedPath << ": " << candidate
                << "/test/tier1.sh does not exist; selecting all subprojects\n";
            return selectAllSubprojects(root);
        }
    }

    if (!sawLine) {
        return selectAllSubprojects(root);
    }
    if (targets.empty()) {
        (void)selectAllSubprojects(root);
    }
    return targets;
}

struct PlanOptions {
    const fs::path &root;
    const EnvLookup &env;
    std::istream &in;
    std::ostream &out;
    std::ostream &err;
};

static void plan(const PlanOptions &options) {
    const std::string event = options.env("EVENT_NAME");
    const std::string baseRef = options.env("PR_BASE_REF");
    const std::string inputLevel = options.env("INPUT_LEVEL");

    const int level = computeLevel(event, baseRef, inputLevel);

    std::vector<std::string> selected;
    if (event == "pull_request") {
        selected = routePullRequest(options.in, options.root, options.err);
    } else {
        selected = selectAllSubprojects(options.root);
    }

    std::string matrix = "[";
    for (size_t index = 0; index < selected.size(); ++index) {
        if (index > 0) {
            matrix.push_back(',');
        }
        matrix += jsonQuote(selected[index]);
    }
    matrix.push_back(']');
    const std::string hasWork = selected.empty() ? "false" : "true";

    const std::string outputPath = options.env("GITHUB_OUTPUT");
    if (outputPath.empty()) {
        throw SextantError("GITHUB_OUTPUT is not set");
    }
    std::ofstream output(outputPath, std::ios::app);
    if (!output) {
        throw SextantError("failed to open GITHUB_OUTPUT: " + outputPath);
    }
    output << "matrix=" << matrix << "\n";
    output << "level=" << level << "\n";
    output << "has_work=" << hasWork << "\n";
    output.close();

    options.out << "sextant: event=" << event << " level=" << level
                << " matrix=" << matrix << "\n";
}

static int runPlan(const fs::path &root, const EnvLookup &env,
                   std::istream &in, std::ostream &out, std::ostream &err) {
    try {
        PlanOptions options{root, env, in, out, err};
        plan(options);
    } catch (const std::exception &error) {
        err << "sextant: " << error.what() << "\n";
        return 1;
    }
    return 0;
}

static int runCli(const std::vector<std::string> &args, const fs::path &root,
                  const EnvLookup &env, std::istream &in, std::ostream &out,
                  std::ostream &err) {
    if (args.empty()) {
        return failWithUsage(err);
    }

    const std::string &command = args.front();
    if (command == "--help") {
        out << usageText;
        return 0;
    }
    if (command == "plan") {
        if (args.size() > 1) {
            return failWithUsage(err,
                                 "unexpected argument for plan: " + args[1]);
        }
        return runPlan(root, env, in, out, err);
    }

    return failWithUsage(err, "unknown command: " + command);
}

#ifndef SEXTANT_TESTING
int main(int argc, char *argv[]) {
    std::vector<std::string> args;
    for (int index = 1; index < argc; ++index) {
        args.emplace_back(argv[index]);
    }
    return runCli(args, fs::current_path(), envValue, std::cin, std::cout,
                  std::cerr);
}
#endif
