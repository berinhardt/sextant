#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <vector>

namespace fs = std::filesystem;

class SextantError : public std::runtime_error {
public:
    explicit SextantError(const std::string &message)
        : std::runtime_error(message) {}
};

struct GitResult {
    int status = -1;
    std::string stdout;
};

class GitRunner {
public:
    virtual ~GitRunner() = default;
    virtual GitResult run(const fs::path &root,
                          const std::vector<std::string> &args) = 0;
};

using PopenFn = FILE *(*)(const char *, const char *);
using EnvLookup = std::function<std::string(const char *)>;

static std::string shellQuote(const std::string &value) noexcept {
    std::string result = "'";
    for (const char ch : value) {
        if (ch == '\'') {
            result += "'\\''";
        } else {
            result.push_back(ch);
        }
    }
    result.push_back('\'');
    return result;
}

static int decodeWaitStatus(int waitStatus) {
    if (waitStatus == -1) {
        return -1;
    }
    if (WIFEXITED(waitStatus)) {
        return WEXITSTATUS(waitStatus);
    }
    if (WIFSIGNALED(waitStatus)) {
        return 128 + WTERMSIG(waitStatus);
    }
    return -1;
}

class SystemGitRunner : public GitRunner {
public:
    explicit SystemGitRunner(PopenFn popenFn = &::popen)
        : popen_(popenFn) {}

    GitResult run(const fs::path &root,
                  const std::vector<std::string> &args) override {
        std::string command =
            "cd " + shellQuote(root.string()) + " 2>/dev/null && git";
        for (const std::string &arg : args) {
            command += " " + shellQuote(arg);
        }
        command += " 2>/dev/null";

        FILE *pipe = popen_(command.c_str(), "r");
        if (!pipe) {
            throw SextantError("failed to start git");
        }

        GitResult result;
        char buffer[4096];
        size_t count = 0;
        while ((count = std::fread(buffer, 1, sizeof(buffer), pipe)) > 0) {
            result.stdout.append(buffer, count);
        }
        result.status = decodeWaitStatus(::pclose(pipe));
        return result;
    }

private:
    PopenFn popen_;
};

static std::string trim(const std::string &value) {
    size_t begin = 0;
    while (begin < value.size() &&
           std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

static std::vector<std::string> splitLines(const std::string &value) noexcept {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < value.size()) {
        const size_t newline = value.find('\n', start);
        std::string line = value.substr(
            start, newline == std::string::npos ? std::string::npos
                                                 : newline - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
        if (newline == std::string::npos) {
            break;
        }
        start = newline + 1;
    }
    return lines;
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
    std::sort(subprojects.begin(), subprojects.end());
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

static bool isAllZeros(const std::string &value) {
    return !value.empty() &&
           std::all_of(value.begin(), value.end(),
                       [](const char ch) { return ch == '0'; });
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

static std::optional<std::vector<std::string>>
diffFiles(GitRunner &git, const fs::path &root, const std::string &base,
          const std::string &head) {
    if (base.empty() || head.empty() || isAllZeros(base)) {
        return std::nullopt;
    }

    std::vector<std::string> args = {
        "-c", "core.quotepath=false", "diff", "--name-only"};
    args.push_back(base + "..." + head);
    GitResult result = git.run(root, args);
    if (result.status == 0) {
        return splitLines(result.stdout);
    }

    args.pop_back();
    args.push_back(base);
    args.push_back(head);
    result = git.run(root, args);
    if (result.status == 0) {
        return splitLines(result.stdout);
    }
    return std::nullopt;
}

static std::vector<std::string>
routePullRequest(GitRunner &git, const fs::path &root,
                 const std::string &baseRef, const std::string &baseSha,
                 const std::string &headSha, std::ostream &err) {
    std::string head = headSha;
    if (head.empty()) {
        const GitResult result = git.run(root, {"rev-parse", "HEAD"});
        if (result.status != 0) {
            throw SextantError("git rev-parse HEAD failed");
        }
        head = trim(result.stdout);
    }

    std::optional<std::vector<std::string>> changed =
        diffFiles(git, root, baseSha, head);
    if (!changed.has_value() && !baseRef.empty()) {
        std::string originRef = "origin/";
        originRef += baseRef;
        std::vector<std::string> ancestorArgs = {"rev-parse", "--verify"};
        ancestorArgs.push_back(originRef);
        const GitResult ancestor = git.run(root, ancestorArgs);
        if (ancestor.status == 0) {
            changed = diffFiles(git, root, trim(ancestor.stdout), head);
        }
    }

    if (!changed.has_value() || changed->empty()) {
        return selectAllSubprojects(root);
    }

    std::vector<std::string> targets;
    std::string lastSubproject;
    for (const std::string &changedPath : *changed) {
        const size_t slash = changedPath.find('/');
        if (slash == std::string::npos || slash == 0) {
            const std::vector<std::string> all = selectAllSubprojects(root);
            err << "sextant: " << changedPath
                << ": not under a subproject directory; selecting all "
                   "subprojects\n";
            return all;
        }
        const std::string candidate = changedPath.substr(0, slash);
        if (candidate == lastSubproject || candidate == "lib") {
            continue;
        }
        if (isFile(root / candidate / "test" / "tier1.sh")) {
            if (std::find(targets.begin(), targets.end(), candidate) ==
                targets.end()) {
                targets.push_back(candidate);
            }
            lastSubproject = candidate;
        } else {
            const std::vector<std::string> all = selectAllSubprojects(root);
            err << "sextant: " << changedPath << ": " << candidate
                << "/test/tier1.sh does not exist; selecting all subprojects\n";
            return all;
        }
    }

    if (targets.empty()) {
        (void)selectAllSubprojects(root);
    } else {
        std::sort(targets.begin(), targets.end());
    }
    return targets;
}

struct DetectOptions {
    const fs::path &root;
    const EnvLookup &env;
    GitRunner &git;
    std::ostream &out;
    std::ostream &err;
};

static void detect(const DetectOptions &options) {
    const std::string event = options.env("EVENT_NAME");
    const std::string baseRef = options.env("PR_BASE_REF");
    const std::string baseSha = options.env("PR_BASE_SHA");
    const std::string headSha = options.env("PR_HEAD_SHA");
    const std::string inputLevel = options.env("INPUT_LEVEL");

    const int level = computeLevel(event, baseRef, inputLevel);

    std::vector<std::string> selected;
    if (event == "pull_request") {
        selected = routePullRequest(options.git, options.root, baseRef, baseSha,
                                    headSha, options.err);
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

static int runCli(const fs::path &root, const EnvLookup &env, GitRunner &git,
                  std::ostream &out, std::ostream &err) {
    try {
        DetectOptions options{root, env, git, out, err};
        detect(options);
    } catch (const std::exception &error) {
        err << "sextant: " << error.what() << "\n";
        return 1;
    }
    return 0;
}

#ifndef SEXTANT_TESTING
int main() {
    SystemGitRunner git;
    return runCli(fs::current_path(), envValue, git, std::cout, std::cerr);
}
#endif
