#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <sys/file.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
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
    "  plan         Determine CI tier and selected subprojects\n"
    "  submodules   Cache and initialize submodules\n";

static int failWithUsage(std::ostream &err,
                         const std::string &message = std::string()) {
    if (!message.empty()) {
        err << "sextant: " << message << "\n";
    }
    err << usageText;
    return 1;
}

static bool startsWith(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() &&
           value.compare(0, prefix.size(), prefix) == 0;
}

static bool endsWith(std::string_view value, std::string_view suffix) {
    return value.size() >= suffix.size() &&
           value.compare(value.size() - suffix.size(), suffix.size(),
                         suffix) == 0;
}

[[gnu::noinline]] static std::string
trimWhitespace(const std::string &value) {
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

class Sha256 {
public:
    static std::string hex(const std::string &input) {
        std::array<uint32_t, 8> hash = {0x6a09e667, 0xbb67ae85, 0x3c6ef372,
                                        0xa54ff53a, 0x510e527f, 0x9b05688c,
                                        0x1f83d9ab, 0x5be0cd19};
        static constexpr std::array<uint32_t, 64> constants = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b,
            0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
            0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7,
            0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
            0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152,
            0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
            0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
            0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
            0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
            0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
            0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

        std::vector<uint8_t> data(input.begin(), input.end());
        const uint64_t bitLength = static_cast<uint64_t>(data.size()) * 8;
        data.push_back(0x80);
        while (data.size() % 64 != 56) {
            data.push_back(0);
        }
        for (int shift = 56; shift >= 0; shift -= 8) {
            data.push_back(static_cast<uint8_t>((bitLength >> shift) & 0xff));
        }

        for (size_t chunk = 0; chunk < data.size(); chunk += 64) {
            std::array<uint32_t, 64> words{};
            for (size_t index = 0; index < 16; ++index) {
                const size_t offset = chunk + index * 4;
                words[index] =
                    (static_cast<uint32_t>(data[offset]) << 24) |
                    (static_cast<uint32_t>(data[offset + 1]) << 16) |
                    (static_cast<uint32_t>(data[offset + 2]) << 8) |
                    static_cast<uint32_t>(data[offset + 3]);
            }
            for (size_t index = 16; index < 64; ++index) {
                const uint32_t s0 =
                    rotateRight(words[index - 15], 7) ^
                    rotateRight(words[index - 15], 18) ^
                    (words[index - 15] >> 3);
                const uint32_t s1 =
                    rotateRight(words[index - 2], 17) ^
                    rotateRight(words[index - 2], 19) ^
                    (words[index - 2] >> 10);
                words[index] =
                    words[index - 16] + s0 + words[index - 7] + s1;
            }

            uint32_t a = hash[0];
            uint32_t b = hash[1];
            uint32_t c = hash[2];
            uint32_t d = hash[3];
            uint32_t e = hash[4];
            uint32_t f = hash[5];
            uint32_t g = hash[6];
            uint32_t h = hash[7];
            for (size_t index = 0; index < 64; ++index) {
                const uint32_t s1 = rotateRight(e, 6) ^ rotateRight(e, 11) ^
                                    rotateRight(e, 25);
                const uint32_t choice = (e & f) ^ (~e & g);
                const uint32_t temp1 = h + s1 + choice + constants[index] +
                                       words[index];
                const uint32_t s0 = rotateRight(a, 2) ^ rotateRight(a, 13) ^
                                    rotateRight(a, 22);
                const uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
                const uint32_t temp2 = s0 + majority;
                h = g;
                g = f;
                f = e;
                e = d + temp1;
                d = c;
                c = b;
                b = a;
                a = temp1 + temp2;
            }
            hash[0] += a;
            hash[1] += b;
            hash[2] += c;
            hash[3] += d;
            hash[4] += e;
            hash[5] += f;
            hash[6] += g;
            hash[7] += h;
        }

        static constexpr char digits[] = "0123456789abcdef";
        std::string output;
        output.reserve(64);
        for (const uint32_t word : hash) {
            for (int shift = 28; shift >= 0; shift -= 4) {
                output.push_back(digits[(word >> shift) & 0xf]);
            }
        }
        return output;
    }

private:
    static uint32_t rotateRight(uint32_t value, unsigned shift) noexcept {
        return (value >> shift) | (value << (32 - shift));
    }
};

struct CommandResult {
    int status = -1;
    std::string out;
    std::string err;
};

static int createUnlinkedTempFile() {
    std::error_code error;
    const fs::path directory = fs::temp_directory_path(error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to find temporary directory: " +
                           error.message());
    }
    // GCOVR_EXCL_STOP
    std::string pattern = (directory / "sextant-command-XXXXXX").string();
    std::vector<char> buffer(pattern.begin(), pattern.end());
    buffer.push_back('\0');
    const int fd = ::mkstemp(buffer.data());
    // GCOVR_EXCL_START
    if (fd < 0) {
        throw SextantError("failed to create temporary file: " +
                           std::string(std::strerror(errno)));
    }
    if (::unlink(buffer.data()) != 0) {
        const int savedError = errno;
        ::close(fd);
        throw SextantError("failed to unlink temporary file: " +
                           std::string(std::strerror(savedError)));
    }
    // GCOVR_EXCL_STOP
    return fd;
}

static std::string readCaptured(int fd) {
    // GCOVR_EXCL_START
    if (::lseek(fd, 0, SEEK_SET) < 0) {
        throw SextantError("failed to rewind captured output: " +
                           std::string(std::strerror(errno)));
    }
    // GCOVR_EXCL_STOP
    std::string content;
    char buffer[4096];
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count > 0) {
            content.append(buffer, static_cast<size_t>(count));
        } else if (count == 0) { // GCOVR_EXCL_BR_LINE
            return content;
        } else if (errno != EINTR) { // GCOVR_EXCL_LINE
            // GCOVR_EXCL_START
            throw SextantError("failed to read captured output: " +
                               std::string(std::strerror(errno)));
            // GCOVR_EXCL_STOP
        }
    }
} // GCOVR_EXCL_LINE

static CommandResult runCommand(const std::vector<std::string> &arguments,
                                 const fs::path &workingDirectory) {
    int outFd = -1;
    int errFd = -1;
    try {
        outFd = createUnlinkedTempFile();
        errFd = createUnlinkedTempFile();
    } catch (...) { // GCOVR_EXCL_LINE
        // GCOVR_EXCL_START
        if (outFd >= 0) {
            ::close(outFd);
        }
        if (errFd >= 0) {
            ::close(errFd);
        }
        throw;
        // GCOVR_EXCL_STOP
    } // GCOVR_EXCL_LINE

    const pid_t pid = ::fork();
    // GCOVR_EXCL_START
    if (pid < 0) {
        const int savedError = errno;
        ::close(outFd);
        ::close(errFd);
        throw SextantError("failed to start process: " +
                           std::string(std::strerror(savedError)));
    }
    // GCOVR_EXCL_STOP
    // GCOVR_EXCL_START
    if (pid == 0) {
        const int nullFd = ::open("/dev/null", O_RDONLY);
        if (nullFd >= 0) {
            (void)::dup2(nullFd, STDIN_FILENO);
            if (nullFd != STDIN_FILENO) {
                ::close(nullFd);
            }
        }
        if (::dup2(outFd, STDOUT_FILENO) < 0 ||
            ::dup2(errFd, STDERR_FILENO) < 0) {
            const std::string message =
                std::string("sextant: failed to redirect output: ") +
                std::strerror(errno) + "\n";
            (void)!::write(STDERR_FILENO, message.data(), message.size());
            ::_exit(127);
        }
        ::close(outFd);
        ::close(errFd);
        if (::chdir(workingDirectory.c_str()) != 0) {
            const std::string message =
                "sextant: failed to enter " + workingDirectory.string() +
                ": " + std::strerror(errno) + "\n";
            (void)!::write(STDERR_FILENO, message.data(), message.size());
            ::_exit(127);
        }

        std::vector<char *> argv;
        argv.reserve(arguments.size() + 1);
        for (const std::string &argument : arguments) {
            argv.push_back(const_cast<char *>(argument.c_str()));
        }
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        const std::string message = "sextant: failed to execute " +
                                    arguments[0] + ": " +
                                    std::strerror(errno) + "\n";
        (void)!::write(STDERR_FILENO, message.data(), message.size());
        ::_exit(127);
    }
    // GCOVR_EXCL_STOP

    int waitStatus = 0;
    while (::waitpid(pid, &waitStatus, 0) < 0) { // GCOVR_EXCL_BR_LINE
        // GCOVR_EXCL_START
        if (errno == EINTR) {
            continue;
        }
        const int savedError = errno;
        ::close(outFd);
        ::close(errFd);
        throw SextantError("failed to wait for process: " +
                           std::string(std::strerror(savedError)));
        // GCOVR_EXCL_STOP
    }

    CommandResult result;
    if (WIFEXITED(waitStatus)) {
        result.status = WEXITSTATUS(waitStatus);
    } else if (WIFSIGNALED(waitStatus)) { // GCOVR_EXCL_BR_LINE
        result.status = 128 + WTERMSIG(waitStatus);
    }
    try {
        result.out = readCaptured(outFd);
        result.err = readCaptured(errFd);
    } catch (...) { // GCOVR_EXCL_LINE
        // GCOVR_EXCL_START
        ::close(outFd);
        ::close(errFd);
        throw;
        // GCOVR_EXCL_STOP
    } // GCOVR_EXCL_LINE
    ::close(outFd);
    ::close(errFd);
    return result;
} // GCOVR_EXCL_LINE

static CommandResult runGit(const fs::path &workingDirectory,
                            const std::vector<std::string> &arguments) {
    std::vector<std::string> command;
    command.reserve(arguments.size() + 1);
    command.push_back("git");
    command.insert(command.end(), arguments.begin(), arguments.end());
    return runCommand(command, workingDirectory);
}

static CommandResult
runBareGit(const fs::path &workingDirectory, const fs::path &bareRepository,
           const std::vector<std::string> &arguments) {
    std::vector<std::string> command = {"git",
                                        "--git-dir=" + bareRepository.string()}; // GCOVR_EXCL_BR_LINE
    command.insert(command.end(), arguments.begin(), arguments.end());
    return runCommand(command, workingDirectory);
}

static std::string commandDetail(const CommandResult &result) {
    std::string detail = trimWhitespace(result.err);
    if (detail.empty()) {
        detail = trimWhitespace(result.out);
    }
    if (detail.empty()) {
        detail = "exit code " + std::to_string(result.status);
    }
    return detail;
} // GCOVR_EXCL_LINE

static void requireSuccess(const CommandResult &result,
                           const std::string &context) {
    if (result.status != 0) {
        throw SextantError(context + ": " + commandDetail(result));
    }
}

class FileLock {
public:
    explicit FileLock(const fs::path &path) {
        fd_ = ::open(path.c_str(), O_RDWR | O_CREAT, 0666);
        if (fd_ < 0) {
            throw SextantError("failed to open lock file " + path.string() +
                               ": " + std::strerror(errno));
        }
        const int flags = ::fcntl(fd_, F_GETFD);
        // GCOVR_EXCL_START
        if (flags < 0 ||
            ::fcntl(fd_, F_SETFD, flags | FD_CLOEXEC) < 0) {
            const int savedError = errno;
            ::close(fd_);
            fd_ = -1;
            throw SextantError("failed to configure lock file " +
                               path.string() + ": " +
                               std::strerror(savedError));
        }
        // GCOVR_EXCL_STOP
        while (::flock(fd_, LOCK_EX) != 0) { // GCOVR_EXCL_BR_LINE
            // GCOVR_EXCL_START
            if (errno == EINTR) {
                continue;
            }
            const int savedError = errno;
            ::close(fd_);
            fd_ = -1;
            throw SextantError("failed to lock " + path.string() + ": " +
                               std::strerror(savedError));
            // GCOVR_EXCL_STOP
        }
    }

    ~FileLock() {
        (void)::flock(fd_, LOCK_UN);
        ::close(fd_);
    }

    FileLock(const FileLock &) = delete;
    FileLock &operator=(const FileLock &) = delete;

private:
    int fd_ = -1;
};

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

static std::vector<std::string> splitNullSeparated(const std::string &text) {
    std::vector<std::string> records;
    size_t start = 0;
    while (start < text.size()) {
        const size_t end = text.find('\0', start);
        if (end == std::string::npos) {
            records.push_back(text.substr(start));
            break;
        }
        records.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return records;
} // GCOVR_EXCL_LINE

struct SubmoduleConfig {
    std::string path;
    std::string url;
};

static std::map<std::string, SubmoduleConfig>
parseSubmoduleConfig(const std::string &text) {
    std::map<std::string, SubmoduleConfig> configs;
    for (const std::string &record : splitNullSeparated(text)) {
        const size_t newline = record.find('\n');
        if (newline == std::string::npos) {
            throw SextantError("malformed .gitmodules output");
        }
        const std::string key = record.substr(0, newline);
        const std::string value = record.substr(newline + 1);
        if (!startsWith(key, "submodule.")) {
            continue;
        }
        const std::string rest = key.substr(10);
        if (endsWith(rest, ".path")) {
            const std::string name = rest.substr(0, rest.size() - 5);
            if (!name.empty()) {
                configs[name].path = value;
            }
        } else if (endsWith(rest, ".url")) {
            const std::string name = rest.substr(0, rest.size() - 4);
            if (!name.empty()) {
                configs[name].url = value;
            }
        }
    }
    return configs;
}

struct Gitlink {
    std::string path;
    std::string commit;
};

static std::vector<Gitlink> parseGitlinks(const std::string &text) {
    std::vector<Gitlink> links;
    for (const std::string &record : splitNullSeparated(text)) {
        if (!startsWith(record, "160000 ")) {
            continue;
        }
        const size_t tab = record.find('\t');
        if (tab == std::string::npos) {
            throw SextantError("malformed gitlink index entry");
        }
        const std::string metadata = record.substr(0, tab);
        const std::string path = record.substr(tab + 1);
        const size_t secondSpace = metadata.find(' ', 7);
        if (secondSpace == std::string::npos ||
            metadata.find(' ', secondSpace + 1) != std::string::npos ||
            path.empty()) {
            throw SextantError("malformed gitlink index entry");
        }
        const std::string commit = metadata.substr(7, secondSpace - 7);
        const std::string stage = metadata.substr(secondSpace + 1);
        if (stage != "0") {
            throw SextantError("unmerged submodule entry: " + path);
        }
        links.push_back({path, commit});
    }
    return links;
}

static bool removeLastPathComponent(std::string &path) {
    if (path.empty()) {
        return false;
    }
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos) {
        path.clear();
    } else {
        path.erase(slash);
    }
    return true;
}

static bool isLocalFilesystemUrl(const std::string &url) {
    if (url.find("://") != std::string::npos) {
        return false;
    }
    const size_t colon = url.find(':');
    const size_t slash = url.find('/');
    return !(colon != std::string::npos && colon > 0 &&
             (slash == std::string::npos || colon < slash));
}

static bool isLocalSubmoduleRemote(const std::string &url) {
    return startsWith(url, "file://") || isLocalFilesystemUrl(url);
}

static std::string absoluteLocalSubmoduleUrl(const fs::path &owner,
                                             const std::string &url) {
    if (!isLocalFilesystemUrl(url)) {
        return url;
    }
    fs::path path(url);
    if (path.is_relative()) {
        path = owner / path;
    }
    std::error_code error;
    const fs::path canonical = fs::weakly_canonical(path, error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to resolve local submodule URL " + url +
                           ": " + error.message());
    }
    // GCOVR_EXCL_STOP
    return canonical.string();
}

static std::string resolveRelativeSubmoduleUrl(const std::string &remoteUrl,
                                               const std::string &url) {
    if (!startsWith(url, "./") && !startsWith(url, "../")) {
        return url;
    }

    std::string base = remoteUrl;
    while (base.size() > 1 && base.back() == '/') {
        base.pop_back();
    }

    enum class BaseKind { Local, Url, Scp };
    BaseKind kind = BaseKind::Local;
    std::string prefix;
    std::string path;
    bool localAbsolute = false;
    const size_t scheme = base.find("://");
    if (scheme != std::string::npos) {
        kind = BaseKind::Url;
        const size_t pathStart = base.find('/', scheme + 3);
        if (pathStart == std::string::npos) {
            prefix = base;
        } else {
            prefix = base.substr(0, pathStart);
            path = base.substr(pathStart);
        }
    } else {
        const size_t colon = base.find(':');
        const size_t slash = base.find('/');
        if (colon != std::string::npos && colon > 0 &&
            (slash == std::string::npos || colon < slash)) {
            kind = BaseKind::Scp;
            prefix = base.substr(0, colon + 1);
            path = base.substr(colon + 1);
        } else {
            path = base;
            localAbsolute = !path.empty() && path.front() == '/';
            while (startsWith(path, "./")) {
                path.erase(0, 2);
            }
        }
    }
    while (!path.empty() && path.back() == '/') {
        path.pop_back();
    }

    size_t position = 0;
    while (position < url.size()) {
        if (url.compare(position, 3, "../") == 0) {
            if (!removeLastPathComponent(path)) {
                throw SextantError(
                    "relative submodule URL escapes remote root: " + url);
            }
            position += 3;
        } else if (url.compare(position, 2, "./") == 0) {
            position += 2;
        } else {
            break;
        }
    }
    std::string remainder = url.substr(position);
    const bool hadTrailingSlash = url.back() == '/';
    while (!remainder.empty() && remainder.back() == '/') {
        remainder.pop_back();
    }
    const bool trailingSlash = hadTrailingSlash && remainder.empty();

    std::string result;
    if (kind == BaseKind::Url) {
        result = prefix + path;
        if (!remainder.empty()) {
            result.push_back('/');
            result += remainder;
        }
    } else if (kind == BaseKind::Scp) {
        result = prefix + path;
        if (!remainder.empty()) {
            if (!path.empty()) {
                result.push_back('/');
            }
            result += remainder;
        }
    } else if (remainder.empty()) {
        result = path;
    } else if (path.empty()) {
        result = (localAbsolute ? "/" : "") + remainder;
    } else {
        result = path + "/" + remainder;
    }
    if (trailingSlash && !result.empty()) {
        result.push_back('/');
    }
    return result;
}

static std::string defaultRemoteUrl(const fs::path &owner) {
    std::string remote = "origin";
    const CommandResult branch =
        runGit(owner, {"symbolic-ref", "--quiet", "--short", "HEAD"}); // GCOVR_EXCL_BR_LINE
    if (branch.status == 0) {
        const std::string branchName = trimWhitespace(branch.out);
        const CommandResult configuredRemote = runGit( // GCOVR_EXCL_BR_LINE
            owner, {"config", "--get", "branch." + branchName + ".remote"}); // GCOVR_EXCL_BR_LINE
        if (configuredRemote.status == 0) {
            const std::string value = trimWhitespace(configuredRemote.out);
            if (!value.empty() && value != ".") {
                remote = value;
            }
        }
    }

    const CommandResult urlResult =
        runGit(owner, {"config", "--get", "remote." + remote + ".url"}); // GCOVR_EXCL_BR_LINE
    const std::string url = trimWhitespace(urlResult.out);
    if (urlResult.status != 0 || url.empty()) {
        throw SextantError(
            "cannot determine default remote URL for relative submodule URLs");
    }
    return url;
}

struct Submodule {
    std::string name;
    std::string path;
    std::string url;
    std::string commit;
};

static std::vector<Submodule>
loadSubmodules(const fs::path &owner, const std::string &parentSourceUrl) {
    const CommandResult index =
        runGit(owner, {"ls-files", "--stage", "-z"}); // GCOVR_EXCL_BR_LINE
    requireSuccess(index, "failed to read submodule index in " +
                              owner.string());
    const std::vector<Gitlink> links = parseGitlinks(index.out);
    if (links.empty()) {
        return {};
    }

    const fs::path gitmodules = owner / ".gitmodules";
    const CommandResult config = runGit( // GCOVR_EXCL_BR_LINE
        owner, {"config", "--file", gitmodules.string(), "--list", "-z"}); // GCOVR_EXCL_BR_LINE
    requireSuccess(config,
                   "failed to read " + gitmodules.string());
    const std::map<std::string, SubmoduleConfig> configs =
        parseSubmoduleConfig(config.out);

    std::string resolutionBase;
    bool resolutionBaseLoaded = false;
    std::vector<Submodule> submodules;
    for (const Gitlink &link : links) {
        std::string name;
        const SubmoduleConfig *found = nullptr;
        for (const auto &[candidateName, candidate] : configs) {
            if (candidate.path == link.path) {
                name = candidateName;
                found = &candidate;
                break;
            }
        }
        if (!found) {
            throw SextantError("submodule " + link.path +
                               " is not listed in .gitmodules");
        }
        if (found->url.empty()) {
            throw SextantError("submodule " + name +
                               " has no url in .gitmodules");
        }

        std::string url = found->url;
        if (startsWith(url, "./") || startsWith(url, "../")) {
            if (!parentSourceUrl.empty()) {
                url = resolveRelativeSubmoduleUrl(parentSourceUrl, url);
            } else {
                if (!resolutionBaseLoaded) {
                    resolutionBase = defaultRemoteUrl(owner);
                    resolutionBaseLoaded = true;
                }
                url = resolveRelativeSubmoduleUrl(resolutionBase, url);
            }
        }
        url = absoluteLocalSubmoduleUrl(owner, url);
        submodules.push_back({name, link.path, url, link.commit});
    }
    return submodules;
}

static fs::path prepareStore(const fs::path &requestedStore) {
    std::error_code error;
    const fs::path absolute = fs::absolute(requestedStore, error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to resolve store path " +
                           requestedStore.string() + ": " + error.message());
    }
    // GCOVR_EXCL_STOP
    fs::create_directories(absolute, error);
    if (error) {
        throw SextantError("failed to create store " + absolute.string() +
                           ": " + error.message());
    }
    const fs::path canonical = fs::canonical(absolute, error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to resolve store path " + absolute.string() +
                           ": " + error.message());
    }
    // GCOVR_EXCL_STOP
    return canonical;
}

static fs::path tempCachePath(const fs::path &cachePath) {
    const std::string base =
        (cachePath.parent_path() /
         ("." + cachePath.filename().string() + ".tmp." +
          std::to_string(static_cast<long long>(::getpid()))))
            .string();
    for (int suffix = 0;; ++suffix) {
        const fs::path candidate =
            base + "." + std::to_string(suffix);
        std::error_code error;
        if (!fs::exists(candidate, error)) {
            return candidate;
        }
    }
}

static void validateBareRepository(const fs::path &owner,
                                   const fs::path &cachePath) {
    const CommandResult result =
        runBareGit(owner, cachePath, {"rev-parse", "--is-bare-repository"}); // GCOVR_EXCL_BR_LINE
    if (result.status != 0 ||
        trimWhitespace(result.out) != "true") { // GCOVR_EXCL_BR_LINE
        throw SextantError("cache path is not a bare Git repository: " +
                           cachePath.string());
    }
}

static bool cacheHasCommit(const fs::path &owner, const fs::path &cachePath,
                           const std::string &commit) {
    const CommandResult result = runBareGit( // GCOVR_EXCL_BR_LINE
        owner, cachePath, {"cat-file", "-e", commit + "^{commit}"}); // GCOVR_EXCL_BR_LINE
    return result.status == 0;
}

static void pinCommit(const fs::path &owner, const fs::path &cachePath,
                      const std::string &commit) {
    const CommandResult result = runBareGit( // GCOVR_EXCL_BR_LINE
        owner, cachePath,
        {"update-ref", "refs/heads/sextant/commits/" + commit, commit}); // GCOVR_EXCL_BR_LINE
    requireSuccess(result, "failed to pin submodule commit " + commit +
                               " in " + cachePath.string());
}

static void fetchMissingCommit(const fs::path &owner,
                               const fs::path &cachePath,
                               const std::string &sourceUrl,
                               const std::string &commit) {
    const std::string pinRef = "refs/heads/sextant/commits/" + commit;
    const CommandResult direct =
        runBareGit(owner, cachePath, // GCOVR_EXCL_BR_LINE
                   {"fetch", "--quiet", "--no-tags", "--", sourceUrl,
                    commit + ":" + pinRef}); // GCOVR_EXCL_BR_LINE
    if (direct.status == 0 && cacheHasCommit(owner, cachePath, commit)) {
        return;
    }

    const CommandResult fallback =
        runBareGit(owner, cachePath, // GCOVR_EXCL_BR_LINE
                   {"fetch", "--quiet", "--no-tags", "--", sourceUrl,
                    "+refs/heads/*:refs/remotes/sextant/heads/*",
                    "+refs/tags/*:refs/tags/*"}); // GCOVR_EXCL_BR_LINE
    if (fallback.status != 0) {
        throw SextantError("failed to fetch submodule commit " + commit +
                           " from " + sourceUrl + ": " +
                           commandDetail(fallback));
    }
    if (!cacheHasCommit(owner, cachePath, commit)) {
        throw SextantError("submodule commit " + commit + " not found in " +
                           sourceUrl);
    }
}

static void ensureCacheLocked(const fs::path &owner,
                              const fs::path &cachePath,
                              const std::string &sourceUrl,
                              const std::string &commit) {
    std::error_code error;
    const bool exists = fs::exists(cachePath, error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to inspect cache " + cachePath.string() +
                           ": " + error.message());
    }
    // GCOVR_EXCL_STOP
    if (!exists) {
        const fs::path temporary = tempCachePath(cachePath);
        try {
            const CommandResult clone = runGit( // GCOVR_EXCL_BR_LINE
                owner, {"clone", "--bare", "--quiet", "--", sourceUrl,
                        temporary.string()}); // GCOVR_EXCL_BR_LINE
            requireSuccess(clone, "failed to clone submodule repository " +
                                      sourceUrl);
            if (!cacheHasCommit(owner, temporary, commit)) {
                fetchMissingCommit(owner, temporary, sourceUrl, commit); // GCOVR_EXCL_BR_LINE
            }
            pinCommit(owner, temporary, commit);
            fs::rename(temporary, cachePath, error);
            // GCOVR_EXCL_START
            if (error) {
                throw SextantError("failed to publish cache " +
                                   cachePath.string() + ": " +
                                   error.message());
            }
            // GCOVR_EXCL_STOP
        } catch (...) {
            std::error_code ignored;
            fs::remove_all(temporary, ignored);
            throw;
        }
        return;
    }

    if (!fs::is_directory(cachePath, error)) {
        throw SextantError("cache path is not a directory: " +
                           cachePath.string());
    }
    validateBareRepository(owner, cachePath);
    if (!cacheHasCommit(owner, cachePath, commit)) {
        fetchMissingCommit(owner, cachePath, sourceUrl, commit);
    }
    pinCommit(owner, cachePath, commit);
}

static bool prepareInitializedSubmodule(const fs::path &owner,
                                        const std::string &path,
                                        const std::string &commit,
                                        const fs::path &cachePath) {
    const fs::path worktree = owner / path;
    std::error_code error;
    if (!fs::exists(worktree / ".git", error)) {
        return false;
    }
    const CommandResult hasCommit =
        runGit(worktree, {"cat-file", "-e", commit + "^{commit}"}); // GCOVR_EXCL_BR_LINE
    if (hasCommit.status == 0) {
        return true;
    }
    const CommandResult fetch = runGit( // GCOVR_EXCL_BR_LINE
        worktree,
        {"-c", "protocol.file.allow=always", "fetch", "--quiet", "--no-tags",
         "--", cachePath.string(), "refs/heads/sextant/commits/" + commit}); // GCOVR_EXCL_BR_LINE
    requireSuccess(fetch, "failed to fetch submodule " + path +
                              " from cache");
    return true;
}

static void runSubmoduleUpdate(const fs::path &owner,
                               const std::string &path,
                               bool noFetch) {
    std::vector<std::string> arguments = {
        "-c", "protocol.file.allow=always", "submodule", "update", "--init"}; // GCOVR_EXCL_BR_LINE
    if (noFetch) {
        arguments.push_back("--no-fetch");
    }
    arguments.push_back("--");
    arguments.push_back(path);
    const CommandResult update = runGit(owner, arguments);
    requireSuccess(update, "failed to initialize submodule " + path);
}

static void configureSubmodule(const fs::path &owner,
                               const std::string &name,
                               const std::string &path,
                               const std::string &commit,
                               const fs::path &cachePath) {
    const CommandResult config = runGit( // GCOVR_EXCL_BR_LINE
        owner, {"config", "--local", "--replace-all",
                "submodule." + name + ".url", cachePath.string()}); // GCOVR_EXCL_BR_LINE
    requireSuccess(config, "failed to configure submodule " + name);
    const bool initialized =
        prepareInitializedSubmodule(owner, path, commit, cachePath);
    runSubmoduleUpdate(owner, path, initialized);
}

static void configureLocalSubmodule(const fs::path &owner,
                                    const std::string &name,
                                    const std::string &path,
                                    const std::string &sourceUrl) {
    const CommandResult config = runGit( // GCOVR_EXCL_BR_LINE
        owner, {"config", "--local", "--replace-all",
                "submodule." + name + ".url", sourceUrl}); // GCOVR_EXCL_BR_LINE
    requireSuccess(config, "failed to configure submodule " + name);
    runSubmoduleUpdate(owner, path, false);
}

static void processSubmoduleTree(const fs::path &owner,
                                 const fs::path &store,
                                 const std::string &parentSourceUrl) {
    const std::vector<Submodule> submodules =
        loadSubmodules(owner, parentSourceUrl);
    for (const Submodule &submodule : submodules) {
        if (isLocalSubmoduleRemote(submodule.url)) {
            configureLocalSubmodule(owner, submodule.name, submodule.path,
                                    submodule.url);
        } else {
            const std::string key = Sha256::hex(submodule.url);
            const fs::path cachePath = store / (key + ".git");
            {
                FileLock lock(store / (key + ".lock"));
                ensureCacheLocked(owner, cachePath, submodule.url,
                                  submodule.commit);
                configureSubmodule(owner, submodule.name, submodule.path,
                                   submodule.commit, cachePath);
            }
        }
        processSubmoduleTree(owner / submodule.path, store, submodule.url);
    }
}

static void submodules(const fs::path &root,
                       const std::string &requestedStore) {
    std::error_code error;
    const fs::path absoluteRoot = fs::absolute(root, error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to resolve superproject path " +
                           root.string() + ": " + error.message());
    }
    // GCOVR_EXCL_STOP
    const fs::path canonicalRoot = fs::weakly_canonical(absoluteRoot, error);
    // GCOVR_EXCL_START
    if (error) {
        throw SextantError("failed to resolve superproject path " +
                           absoluteRoot.string() + ": " + error.message());
    }
    // GCOVR_EXCL_STOP
    const fs::path store = prepareStore(requestedStore);
    processSubmoduleTree(canonicalRoot, store, "");
}

static int runSubmodules(const fs::path &root, const std::string &store,
                         std::ostream &err) {
    try {
        submodules(root, store);
    } catch (const std::exception &error) { // GCOVR_EXCL_BR_LINE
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
    if (command == "submodules") {
        std::string store = "/git-cache";
        bool storeSet = false;
        for (size_t index = 1; index < args.size(); ++index) {
            const std::string &argument = args[index];
            if (argument == "--store") {
                if (storeSet) {
                    return failWithUsage(err,
                                         "--store specified more than once");
                }
                if (index + 1 >= args.size()) {
                    return failWithUsage(err, "--store requires a path");
                }
                store = args[++index];
                storeSet = true;
            } else if (startsWith(argument, "--store=")) {
                if (storeSet) {
                    return failWithUsage(err,
                                         "--store specified more than once");
                }
                store = argument.substr(8);
                storeSet = true;
            } else {
                return failWithUsage(
                    err, "unexpected argument for submodules: " + argument);
            }
        }
        if (store.empty()) {
            return failWithUsage(err, "--store requires a non-empty path");
        }
        return runSubmodules(root, store, err);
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
