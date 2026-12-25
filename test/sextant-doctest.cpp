#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#define SEXTANT_TESTING
#include "../src/sextant-detect.cpp"

#include <map>

namespace {

class TempDir {
public:
    TempDir() {
        std::string pattern =
            (fs::temp_directory_path() / "sextant-test-XXXXXX").string();
        std::vector<char> buffer(pattern.begin(), pattern.end());
        buffer.push_back('\0');
        const char *created = ::mkdtemp(buffer.data());
        if (!created) {
            throw std::runtime_error("mkdtemp failed");
        }
        path_ = created;
    }

    ~TempDir() {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    const fs::path &path() const { return path_; }

private:
    fs::path path_;
};

class FakeGitRunner : public GitRunner {
public:
    struct Call {
        fs::path root;
        std::vector<std::string> args;
    };

    std::vector<Call> calls;
    std::vector<GitResult> results;

    GitResult run(const fs::path &root,
                  const std::vector<std::string> &args) override {
        calls.push_back({root, args});
        if (next_ < results.size()) {
            return results[next_++];
        }
        return GitResult{1, ""};
    }

private:
    size_t next_ = 0;
};

void writeText(const fs::path &path, const std::string &content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path);
    if (!out) {
        throw std::runtime_error("failed to write test file");
    }
    out << content;
}

void makeProject(const fs::path &root, const std::string &name) {
    writeText(root / name / "test" / "tier1.sh", "#!/bin/sh\n");
}

EnvLookup envFrom(std::map<std::string, std::string> values) {
    return [values = std::move(values)](const char *name) {
        const auto it = values.find(name);
        return it == values.end() ? std::string{} : it->second;
    };
}

FILE *nullPopen(const char *, const char *) { return nullptr; }

class ThrowingGitRunner : public GitRunner {
public:
    GitResult run(const fs::path &,
                  const std::vector<std::string> &) override {
        throw 7;
    }
};

} // namespace

TEST_CASE("shellQuote quotes normal values and single quotes") {
    CHECK(shellQuote("abc") == "'abc'");
    CHECK(shellQuote("a'b") == "'a'\\''b'");
}

TEST_CASE("decodeWaitStatus handles exit, signal, stopped, and error") {
    CHECK(decodeWaitStatus(-1) == -1);
    CHECK(decodeWaitStatus(3 << 8) == 3);
    CHECK(decodeWaitStatus(15) == 128 + 15);
    CHECK(decodeWaitStatus(0x7f) == -1);
}

TEST_CASE("SystemGitRunner runs git and reports launch failures") {
    TempDir dir;
    SystemGitRunner runner;
    const GitResult version = runner.run(dir.path(), {"--version"});
    CHECK(version.status == 0);
    CHECK(version.stdout.find("git version") != std::string::npos);

    const GitResult missing =
        runner.run(dir.path() / "does-not-exist", {"status"});
    CHECK(missing.status != 0);

    SystemGitRunner failing(nullPopen);
    CHECK_THROWS_WITH_AS(failing.run(dir.path(), {"--version"}),
                         "failed to start git", SextantError);
}

TEST_CASE("trim removes surrounding whitespace") {
    CHECK(trim("") == "");
    CHECK(trim(" \t\n") == "");
    CHECK(trim("  abc  ") == "abc");
    CHECK(trim("a b") == "a b");
}

TEST_CASE("splitLines handles CRLF, blank lines, and final lines") {
    CHECK(splitLines("").empty());
    CHECK(splitLines("\n").empty());
    CHECK(splitLines("a\r\nb\n\nc") ==
          std::vector<std::string>{"a", "b", "c"});
    CHECK(splitLines("\r\n") == std::vector<std::string>{});
}

TEST_CASE("jsonQuote escapes JSON control and special characters") {
    CHECK(jsonQuote("plain") == "\"plain\"");
    const std::string special = "\"\\\b\f\n\r\t";
    CHECK(jsonQuote(special) == "\"\\\"\\\\\\b\\f\\n\\r\\t\"");
    CHECK(jsonQuote(std::string(1, '\x01')) == "\"\\u0001\"");
}

TEST_CASE("envValue reads set variables and returns empty when unset") {
    ::setenv("SEXTANT_TEST_ENV", "value", 1);
    CHECK(envValue("SEXTANT_TEST_ENV") == "value");
    ::unsetenv("SEXTANT_TEST_ENV");
    CHECK(envValue("SEXTANT_TEST_ENV") == "");
}

TEST_CASE("isFile recognizes regular files only") {
    TempDir dir;
    writeText(dir.path() / "file", "x");
    CHECK(isFile(dir.path() / "file"));
    CHECK_FALSE(isFile(dir.path() / "missing"));
    CHECK_FALSE(isFile(dir.path()));
}

TEST_CASE("discoverSubprojects finds sorted directories with tier1.sh") {
    TempDir dir;
    makeProject(dir.path(), "sloop");
    makeProject(dir.path(), "Catalyst");
    writeText(dir.path() / "docs" / "test" / "tier2.sh", "#!/bin/sh\n");
    writeText(dir.path() / "README.md", "readme\n");

    CHECK(discoverSubprojects(dir.path()) ==
          std::vector<std::string>{"Catalyst", "sloop"});
    CHECK(discoverSubprojects(dir.path() / "missing").empty());
}

TEST_CASE("computeLevel maps events, branches, and dispatch levels") {
    CHECK(computeLevel("release", "", "") == 5);
    CHECK(computeLevel("workflow_dispatch", "", "") == 5);
    CHECK(computeLevel("workflow_dispatch", "", "1") == 1);
    CHECK(computeLevel("workflow_dispatch", "", "5") == 5);
    CHECK(computeLevel("pull_request", "develop", "") == 3);
    CHECK(computeLevel("pull_request", "master", "") == 4);
    CHECK(computeLevel("pull_request", "feature/foo", "") == 2);

    CHECK_THROWS_WITH_AS(computeLevel("workflow_dispatch", "", "0"),
                         "invalid workflow_dispatch level: \"0\"",
                         SextantError);
    CHECK_THROWS_WITH_AS(computeLevel("workflow_dispatch", "", "6"),
                         "invalid workflow_dispatch level: \"6\"",
                         SextantError);
    CHECK_THROWS_WITH_AS(computeLevel("workflow_dispatch", "", "10"),
                         "invalid workflow_dispatch level: \"10\"",
                         SextantError);
    const std::string longLevel(64, '9');
    CHECK_THROWS_WITH_AS(computeLevel("workflow_dispatch", "", longLevel),
                         ("invalid workflow_dispatch level: \"" + longLevel +
                          "\"")
                             .c_str(),
                         SextantError);
    CHECK_THROWS_WITH_AS(computeLevel("push", "", ""),
                         "unsupported workflow event: \"push\"", SextantError);
}

TEST_CASE("isAllZeros distinguishes empty, zero, and non-zero values") {
    CHECK_FALSE(isAllZeros(""));
    CHECK(isAllZeros("000"));
    CHECK_FALSE(isAllZeros("001"));
    CHECK_FALSE(isAllZeros("abc"));
}

TEST_CASE("diffFiles handles empty inputs, ranges, and fallbacks") {
    TempDir dir;
    FakeGitRunner git;
    git.results.push_back(GitResult{0, "Catalyst/a.cpp\r\nsloop/b.cpp\n"});
    const auto changed = diffFiles(git, dir.path(), "base", "head");
    REQUIRE(changed.has_value());
    CHECK(*changed == std::vector<std::string>{"Catalyst/a.cpp",
                                               "sloop/b.cpp"});
    REQUIRE(git.calls.size() == 1);
    CHECK(git.calls[0].args ==
          std::vector<std::string>{"-c", "core.quotepath=false", "diff",
                                   "--name-only", "base...head"});

    FakeGitRunner fallback;
    fallback.results.push_back(GitResult{1, ""});
    fallback.results.push_back(GitResult{0, "x.cpp\n"});
    const auto fallbackChanged =
        diffFiles(fallback, dir.path(), "base", "head");
    REQUIRE(fallbackChanged.has_value());
    CHECK(*fallbackChanged == std::vector<std::string>{"x.cpp"});
    REQUIRE(fallback.calls.size() == 2);
    CHECK(fallback.calls[1].args ==
          std::vector<std::string>{"-c", "core.quotepath=false", "diff",
                                   "--name-only", "base", "head"});

    FakeGitRunner failing;
    failing.results.push_back(GitResult{1, ""});
    failing.results.push_back(GitResult{1, ""});
    CHECK_FALSE(diffFiles(failing, dir.path(), "base", "head").has_value());

    FakeGitRunner unused;
    CHECK_FALSE(diffFiles(unused, dir.path(), "", "head").has_value());
    CHECK_FALSE(diffFiles(unused, dir.path(), "base", "").has_value());
    CHECK_FALSE(
        diffFiles(unused, dir.path(), std::string(40, '0'), "head")
            .has_value());
    CHECK(unused.calls.empty());
}

TEST_CASE("routePullRequest resolves HEAD and routes selected projects") {
    TempDir dir;
    makeProject(dir.path(), "sloop");
    FakeGitRunner git;
    git.results.push_back(GitResult{0, " abc123 \n"});
    git.results.push_back(GitResult{0, "sloop/a.cpp\n"});
    std::ostringstream err;
    const auto selected =
        routePullRequest(git, dir.path(), "", "base", "", err);
    CHECK(selected == std::vector<std::string>{"sloop"});
    CHECK(err.str().empty());
    REQUIRE(git.calls.size() == 2);
    CHECK(git.calls[0].args ==
          std::vector<std::string>{"rev-parse", "HEAD"});
    CHECK(git.calls[1].args.back() == "base...abc123");
}

TEST_CASE("routePullRequest fails when HEAD cannot be resolved") {
    TempDir dir;
    FakeGitRunner git;
    git.results.push_back(GitResult{1, ""});
    std::ostringstream err;
    CHECK_THROWS_WITH_AS(
        routePullRequest(git, dir.path(), "", "base", "", err),
        "git rev-parse HEAD failed", SextantError);
}

TEST_CASE("routePullRequest returns all for empty, failed, or fallback diffs") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    makeProject(dir.path(), "sloop");
    const std::vector<std::string> projects = {"Catalyst", "sloop"};

    FakeGitRunner emptyDiff;
    emptyDiff.results.push_back(GitResult{0, ""});
    std::ostringstream err;
    CHECK(routePullRequest(emptyDiff, dir.path(), "", "base", "head", err) ==
          projects);

    FakeGitRunner failedNoFallback;
    failedNoFallback.results.push_back(GitResult{1, ""});
    failedNoFallback.results.push_back(GitResult{1, ""});
    CHECK(routePullRequest(failedNoFallback, dir.path(), "", "base", "head",
                           err) == projects);

    FakeGitRunner fallback;
    fallback.results.push_back(GitResult{1, ""});
    fallback.results.push_back(GitResult{1, ""});
    fallback.results.push_back(GitResult{0, " deadbeef \n"});
    fallback.results.push_back(GitResult{0, "Catalyst/a.cpp\n"});
    CHECK(routePullRequest(fallback, dir.path(), "develop", "base", "head",
                           err) == std::vector<std::string>{"Catalyst"});
    REQUIRE(fallback.calls.size() == 4);
    CHECK(fallback.calls[2].args ==
          std::vector<std::string>{"rev-parse", "--verify",
                                   "origin/develop"});
    CHECK(fallback.calls[3].args.back() == "deadbeef...head");

    FakeGitRunner missingOrigin;
    missingOrigin.results.push_back(GitResult{1, ""});
    missingOrigin.results.push_back(GitResult{1, ""});
    missingOrigin.results.push_back(GitResult{1, ""});
    CHECK(routePullRequest(missingOrigin, dir.path(), "develop", "base",
                           "head", err) == projects);

    FakeGitRunner longBaseRef;
    longBaseRef.results.push_back(GitResult{1, ""});
    longBaseRef.results.push_back(GitResult{1, ""});
    longBaseRef.results.push_back(GitResult{1, ""});
    const std::string longRef(64, 'r');
    CHECK(routePullRequest(longBaseRef, dir.path(), longRef, "base", "head",
                           err) == projects);
}

TEST_CASE("routePullRequest warns for invalid paths and skips lib") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    makeProject(dir.path(), "sloop");
    const std::vector<std::string> projects = {"Catalyst", "sloop"};

    FakeGitRunner rootFile;
    rootFile.results.push_back(GitResult{0, "README.md\n"});
    std::ostringstream err;
    CHECK(routePullRequest(rootFile, dir.path(), "", "base", "head", err) ==
          projects);
    CHECK(err.str() ==
          "sextant: README.md: not under a subproject directory; selecting "
          "all subprojects\n");

    FakeGitRunner absolutePath;
    absolutePath.results.push_back(GitResult{0, "/absolute\n"});
    std::ostringstream absErr;
    CHECK(routePullRequest(absolutePath, dir.path(), "", "base", "head",
                           absErr) == projects);
    CHECK(absErr.str().find("/absolute") != std::string::npos);

    FakeGitRunner unknown;
    unknown.results.push_back(GitResult{0, "docs/guide.md\n"});
    std::ostringstream unknownErr;
    CHECK(routePullRequest(unknown, dir.path(), "", "base", "head",
                           unknownErr) == projects);
    CHECK(unknownErr.str() ==
          "sextant: docs/guide.md: docs/test/tier1.sh does not exist; "
          "selecting all subprojects\n");

    FakeGitRunner libOnly;
    libOnly.results.push_back(GitResult{0, "lib/SDL/README\n"});
    std::ostringstream libOnlyErr;
    CHECK(routePullRequest(libOnly, dir.path(), "", "base", "head",
                           libOnlyErr) == std::vector<std::string>{});
    CHECK(libOnlyErr.str().empty());

    FakeGitRunner libAndProject;
    libAndProject.results.push_back(
        GitResult{0, "lib/SDL/README\nsloop/a.cpp\nCatalyst/b.cpp\n"});
    std::ostringstream libErr;
    CHECK(routePullRequest(libAndProject, dir.path(), "", "base", "head",
                           libErr) ==
          std::vector<std::string>{"Catalyst", "sloop"});
    CHECK(libErr.str().empty());

    FakeGitRunner repeated;
    repeated.results.push_back(GitResult{
        0, "Catalyst/a.cpp\nCatalyst/b.cpp\nsloop/c.cpp\nCatalyst/d.cpp\n"});
    std::ostringstream repeatedErr;
    CHECK(routePullRequest(repeated, dir.path(), "", "base", "head",
                           repeatedErr) ==
          std::vector<std::string>{"Catalyst", "sloop"});
    CHECK(repeatedErr.str().empty());
}

TEST_CASE("detect routes non-PR events and writes outputs") {
    TempDir dir;
    makeProject(dir.path(), "sloop");
    makeProject(dir.path(), "Catalyst");
    const fs::path output = dir.path() / "github-output";
    writeText(output, "existing=1\n");
    FakeGitRunner git;
    std::ostringstream out;
    std::ostringstream err;
    DetectOptions options{
        dir.path(),
        envFrom({{"EVENT_NAME", "release"}, {"GITHUB_OUTPUT", output.string()}}),
        git,
        out,
        err,
    };
    detect(options);
    CHECK(out.str() ==
          "sextant: event=release level=5 matrix=[\"Catalyst\",\"sloop\"]\n");
    CHECK(err.str().empty());
    std::ifstream input(output);
    const std::string contents((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
    CHECK(contents ==
          "existing=1\n"
          "matrix=[\"Catalyst\",\"sloop\"]\n"
          "level=5\n"
          "has_work=true\n");
    CHECK(git.calls.empty());
}

TEST_CASE("detect routes PRs, including empty selections") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    const fs::path output = dir.path() / "github-output";
    FakeGitRunner git;
    git.results.push_back(GitResult{0, "Catalyst/a.cpp\n"});
    std::ostringstream out;
    std::ostringstream err;
    DetectOptions options{
        dir.path(),
        envFrom({{"EVENT_NAME", "pull_request"},
                 {"PR_BASE_REF", "develop"},
                 {"PR_BASE_SHA", "base"},
                 {"PR_HEAD_SHA", "head"},
                 {"GITHUB_OUTPUT", output.string()}}),
        git,
        out,
        err,
    };
    detect(options);
    CHECK(out.str() ==
          "sextant: event=pull_request level=3 matrix=[\"Catalyst\"]\n");
    std::ifstream input(output);
    const std::string contents((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
    CHECK(contents == "matrix=[\"Catalyst\"]\nlevel=3\nhas_work=true\n");

    const fs::path emptyOutput = dir.path() / "github-output-empty";
    FakeGitRunner libGit;
    libGit.results.push_back(GitResult{0, "lib/SDL/README\n"});
    std::ostringstream emptyOut;
    DetectOptions emptyOptions{
        dir.path(),
        envFrom({{"EVENT_NAME", "pull_request"},
                 {"PR_BASE_REF", "develop"},
                 {"PR_BASE_SHA", "base"},
                 {"PR_HEAD_SHA", "head"},
                 {"GITHUB_OUTPUT", emptyOutput.string()}}),
        libGit,
        emptyOut,
        err,
    };
    detect(emptyOptions);
    CHECK(emptyOut.str() ==
          "sextant: event=pull_request level=3 matrix=[]\n");
    std::ifstream emptyInput(emptyOutput);
    const std::string emptyContents((std::istreambuf_iterator<char>(emptyInput)),
                                    std::istreambuf_iterator<char>());
    CHECK(emptyContents == "matrix=[]\nlevel=3\nhas_work=false\n");
}

TEST_CASE("detect reports configuration and output errors") {
    TempDir dir;
    writeText(dir.path() / "README.md", "readme\n");
    FakeGitRunner git;
    std::ostringstream out;
    std::ostringstream err;

    CHECK_THROWS_WITH_AS(
        detect({dir.path(),
                envFrom({{"EVENT_NAME", "release"},
                         {"GITHUB_OUTPUT", (dir.path() / "out").string()}}),
                git, out, err}),
        "no subprojects discovered (expected ./<name>/test/tier1.sh)",
        SextantError);

    makeProject(dir.path(), "Catalyst");
    CHECK_THROWS_WITH_AS(
        detect({dir.path(), envFrom({{"EVENT_NAME", "release"}}), git, out,
                err}),
        "GITHUB_OUTPUT is not set", SextantError);

    const std::string expectedOpenError =
        "failed to open GITHUB_OUTPUT: " + dir.path().string();
    CHECK_THROWS_WITH_AS(
        detect({dir.path(),
                envFrom({{"EVENT_NAME", "release"},
                         {"GITHUB_OUTPUT", dir.path().string()}}),
                git, out, err}),
        expectedOpenError.c_str(), SextantError);
}

TEST_CASE("runCli returns success and reports caught exceptions") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    const fs::path output = dir.path() / "output";
    FakeGitRunner git;
    std::ostringstream out;
    std::ostringstream err;
    const int ok = runCli(
        dir.path(),
        envFrom({{"EVENT_NAME", "release"}, {"GITHUB_OUTPUT", output.string()}}),
        git, out, err);
    CHECK(ok == 0);
    CHECK(out.str() == "sextant: event=release level=5 matrix=[\"Catalyst\"]\n");
    CHECK(err.str().empty());

    std::ostringstream failOut;
    std::ostringstream failErr;
    const int failed =
        runCli(dir.path(), envFrom({{"EVENT_NAME", "push"}}), git, failOut,
               failErr);
    CHECK(failed == 1);
    CHECK(failOut.str().empty());
    CHECK(failErr.str() == "sextant: unsupported workflow event: \"push\"\n");

    ThrowingGitRunner throwingGit;
    std::ostringstream throwOut;
    std::ostringstream throwErr;
    CHECK_THROWS_AS(
        runCli(dir.path(),
               envFrom({{"EVENT_NAME", "pull_request"},
                        {"PR_BASE_REF", "develop"},
                        {"PR_BASE_SHA", "base"},
                        {"PR_HEAD_SHA", "head"},
                        {"GITHUB_OUTPUT", output.string()}}),
               throwingGit, throwOut, throwErr),
        int);
}

TEST_CASE("SystemGitRunner and runCli work end-to-end with real git") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    writeText(dir.path() / "Catalyst" / "a.cpp", "one\n");
    SystemGitRunner git;
    CHECK(git.run(dir.path(), {"init", "-q", "-b", "main"}).status == 0);
    CHECK(git.run(dir.path(), {"add", "-A"}).status == 0);
    CHECK(git.run(dir.path(),
                  {"-c", "user.name=Test", "-c",
                   "user.email=test@example.com", "commit", "-q", "-m",
                   "base"})
              .status == 0);
    const std::string base =
        trim(git.run(dir.path(), {"rev-parse", "HEAD"}).stdout);
    writeText(dir.path() / "Catalyst" / "a.cpp", "two\n");
    CHECK(git.run(dir.path(), {"add", "-A"}).status == 0);
    CHECK(git.run(dir.path(),
                  {"-c", "user.name=Test", "-c",
                   "user.email=test@example.com", "commit", "-q", "-m",
                   "change"})
              .status == 0);
    const std::string head =
        trim(git.run(dir.path(), {"rev-parse", "HEAD"}).stdout);
    const fs::path output = dir.path() / "github-output";
    std::ostringstream out;
    std::ostringstream err;
    const int status = runCli(
        dir.path(),
        envFrom({{"EVENT_NAME", "pull_request"},
                 {"PR_BASE_REF", "develop"},
                 {"PR_BASE_SHA", base},
                 {"PR_HEAD_SHA", head},
                 {"GITHUB_OUTPUT", output.string()}}),
        git, out, err);
    CHECK(status == 0);
    CHECK(out.str() ==
          "sextant: event=pull_request level=3 matrix=[\"Catalyst\"]\n");
    CHECK(err.str().empty());
    std::ifstream input(output);
    const std::string contents((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
    CHECK(contents == "matrix=[\"Catalyst\"]\nlevel=3\nhas_work=true\n");
}
