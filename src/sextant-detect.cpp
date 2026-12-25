#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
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

static GitResult runGit(const fs::path &root,
                        const std::vector<std::string> &args) {
    int pipeFd[2];
    if (::pipe(pipeFd) != 0) {
        throw SextantError("failed to create pipe for git");
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipeFd[0]);
        ::close(pipeFd[1]);
        throw SextantError("failed to fork git");
    }

    if (pid == 0) {
        ::close(pipeFd[0]);
        if (::dup2(pipeFd[1], STDOUT_FILENO) < 0) {
            _exit(127);
        }
        ::close(pipeFd[1]);

        const int devNull = ::open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            ::dup2(devNull, STDERR_FILENO);
            ::close(devNull);
        }

        const std::string rootString = root.string();
        if (::chdir(rootString.c_str()) != 0) {
            _exit(127);
        }

        std::vector<std::string> command;
        command.push_back("git");
        command.insert(command.end(), args.begin(), args.end());
        std::vector<char *> argv;
        argv.reserve(command.size() + 1);
        for (std::string &item : command) {
            argv.push_back(item.data());
        }
        argv.push_back(nullptr);
        ::execvp("git", argv.data());
        _exit(127);
    }

    ::close(pipeFd[1]);
    std::string output;
    char buffer[4096];
    for (;;) {
        const ssize_t count = ::read(pipeFd[0], buffer, sizeof(buffer));
        if (count > 0) {
            output.append(buffer, static_cast<size_t>(count));
            continue;
        }
        if (count < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    ::close(pipeFd[0]);

    int waitStatus = 0;
    for (;;) {
        const pid_t waited = ::waitpid(pid, &waitStatus, 0);
        if (waited < 0 && errno == EINTR) {
            continue;
        }
        break;
    }

    GitResult result;
    if (WIFEXITED(waitStatus)) {
        result.status = WEXITSTATUS(waitStatus);
    } else if (WIFSIGNALED(waitStatus)) {
        result.status = 128 + WTERMSIG(waitStatus);
    }
    result.stdout = std::move(output);
    return result;
}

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

static std::vector<std::string> splitLines(const std::string &value) {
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
diffFiles(const fs::path &root, const std::string &base,
          const std::string &head) {
    if (base.empty() || head.empty() || isAllZeros(base)) {
        return std::nullopt;
    }

    const std::vector<std::vector<std::string>> ranges = {
        {base + "..." + head},
        {base, head},
    };
    for (const std::vector<std::string> &range : ranges) {
        std::vector<std::string> args = {
            "-c", "core.quotepath=false", "diff", "--name-only"};
        args.insert(args.end(), range.begin(), range.end());
        const GitResult result = runGit(root, args);
        if (result.status == 0) {
            return splitLines(result.stdout);
        }
    }
    return std::nullopt;
}

static std::vector<std::string>
routePullRequest(const fs::path &root,
                 const std::vector<std::string> &subprojects,
                 const std::string &baseRef, const std::string &baseSha,
                 const std::string &headSha) {
    std::string head = headSha;
    if (head.empty()) {
        const GitResult result = runGit(root, {"rev-parse", "HEAD"});
        if (result.status != 0) {
            throw SextantError("git rev-parse HEAD failed");
        }
        head = trim(result.stdout);
    }

    std::optional<std::vector<std::string>> changed =
        diffFiles(root, baseSha, head);
    if (!changed.has_value() && !baseRef.empty()) {
        const GitResult ancestor =
            runGit(root, {"rev-parse", "--verify", "origin/" + baseRef});
        if (ancestor.status == 0) {
            changed = diffFiles(root, trim(ancestor.stdout), head);
        }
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
    try {
        detect();
    } catch (const std::exception &error) {
        std::cerr << "sextant: " << error.what() << "\n";
        return 1;
    }
    return 0;
}
