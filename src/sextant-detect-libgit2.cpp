#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "libgit2-diff.hpp"

namespace fs = std::filesystem;

class SextantError : public std::runtime_error {
public:
    explicit SextantError(const std::string &message)
        : std::runtime_error(message) {}
};

static std::string jsonQuote(const std::string &value) {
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
    for (const fs::directory_entry &entry :
         fs::directory_iterator(root, error)) {
        if (error) {
            break;
        }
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
        const std::string raw = inputLevel.empty() ? "5" : inputLevel;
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

static std::optional<std::vector<std::string>>
diffFiles(git_repository *repo, const std::string &base,
          const std::string &head) {
    if (!repo || base.empty() || head.empty() || isAllZeros(base)) {
        return std::nullopt;
    }
    std::vector<std::string> paths;
    const bool ok = git2util::diffRanges(
        repo, base, head,
        [&paths](const std::string &path) { paths.push_back(path); });
    if (!ok) {
        return std::nullopt;
    }
    return paths;
}

static std::vector<std::string>
routePullRequest(const fs::path &root,
                 const std::vector<std::string> &subprojects,
                 const std::string &baseRef, const std::string &baseSha,
                 const std::string &headSha) {
    git2util::RepositoryPtr repo =
        git2util::openRepository(root.string());
    std::string head = headSha;
    if (head.empty()) {
        if (!repo || !git2util::resolveCommitHex(repo.get(), "HEAD", head)) {
            throw SextantError("git rev-parse HEAD failed");
        }
    }

    std::optional<std::vector<std::string>> changed =
        diffFiles(repo.get(), baseSha, head);
    if (!changed.has_value() && !baseRef.empty() && repo) {
        changed = diffFiles(repo.get(), "origin/" + baseRef, head);
    }

    if (!changed.has_value() || changed->empty()) {
        return subprojects;
    }

    std::set<std::string> selected;
    for (const std::string &changedPath : *changed) {
        const size_t slash = changedPath.find('/');
        if (slash == std::string::npos || slash == 0) {
            std::cerr << "sextant: " << changedPath
                      << ": not under a subproject directory; selecting all "
                         "subprojects\n";
            return subprojects;
        }
        const std::string candidate = changedPath.substr(0, slash);
        if (candidate == "lib") {
            continue;
        }
        if (std::find(subprojects.begin(), subprojects.end(), candidate) ==
            subprojects.end()) {
            std::cerr << "sextant: " << changedPath << ": " << candidate
                      << "/test/tier1.sh does not exist; selecting all "
                         "subprojects\n";
            return subprojects;
        }
        selected.insert(candidate);
    }

    std::vector<std::string> result;
    for (const std::string &subproject : subprojects) {
        if (selected.count(subproject) > 0) {
            result.push_back(subproject);
        }
    }
    return result;
}

static void detect() {
    const fs::path root = fs::current_path();
    const std::string event = envValue("EVENT_NAME");
    const std::string baseRef = envValue("PR_BASE_REF");
    const std::string baseSha = envValue("PR_BASE_SHA");
    const std::string headSha = envValue("PR_HEAD_SHA");
    const std::string inputLevel = envValue("INPUT_LEVEL");

    const int level = computeLevel(event, baseRef, inputLevel);

    const std::vector<std::string> subprojects = discoverSubprojects(root);
    if (subprojects.empty()) {
        throw SextantError(
            "no subprojects discovered (expected ./<name>/test/tier1.sh)");
    }

    const std::vector<std::string> selected =
        event == "pull_request"
            ? routePullRequest(root, subprojects, baseRef, baseSha, headSha)
            : subprojects;

    std::string matrix = "[";
    for (size_t index = 0; index < selected.size(); ++index) {
        if (index > 0) {
            matrix.push_back(',');
        }
        matrix += jsonQuote(selected[index]);
    }
    matrix.push_back(']');
    const std::string hasWork = selected.empty() ? "false" : "true";

    const std::string outputPath = envValue("GITHUB_OUTPUT");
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

    std::cout << "sextant: event=" << event << " level=" << level
              << " matrix=" << matrix << "\n";
}

int main() {
    git_libgit2_init();
    int result = 0;
    try {
        detect();
    } catch (const std::exception &error) {
        std::cerr << "sextant: " << error.what() << "\n";
        result = 1;
    }
    git_libgit2_shutdown();
    return result;
}
