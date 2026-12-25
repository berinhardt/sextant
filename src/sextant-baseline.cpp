#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

static std::string envValue(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

int main() {
    const std::string base = envValue("PR_BASE_SHA");
    const std::string head = envValue("PR_HEAD_SHA");
    if (base.empty() || head.empty()) {
        return 0;
    }

    std::vector<std::string> command = {
        "git",
        "-c",
        "core.quotepath=false",
        "diff",
        "--name-only",
        base + "..." + head,
    };
    std::vector<char *> argv;
    argv.reserve(command.size() + 1);
    for (std::string &item : command) {
        argv.push_back(item.data());
    }
    argv.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0) {
        return 1;
    }
    if (pid == 0) {
        const int devNull = ::open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            ::dup2(devNull, STDERR_FILENO);
            ::close(devNull);
        }
        ::execvp("git", argv.data());
        _exit(127);
    }

    int waitStatus = 0;
    for (;;) {
        const pid_t waited = ::waitpid(pid, &waitStatus, 0);
        if (waited < 0 && errno == EINTR) {
            continue;
        }
        break;
    }
    return WIFEXITED(waitStatus) ? WEXITSTATUS(waitStatus) : 1;
}
