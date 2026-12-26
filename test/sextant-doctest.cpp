#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#define SEXTANT_TESTING
#include "../src/sextant.cpp"

#include <algorithm>
#include <map>
#include <sstream>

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

std::vector<std::string> routeText(const std::string &text,
                                   const fs::path &root, std::ostream &err) {
    std::istringstream input(text);
    return routePullRequest(input, root, err);
}

std::vector<std::string> sorted(std::vector<std::string> values) {
    std::sort(values.begin(), values.end());
    return values;
}

} // namespace

TEST_CASE("jsonQuote escapes JSON control and special characters") {
    CHECK(jsonQuote("plain") == "\"plain\"");
    const std::string special = "\"\\\b\f\n\r\t";
    CHECK(jsonQuote(special) == "\"\\\"\\\\\\b\\f\\n\\r\\t\"");
    CHECK(jsonQuote(std::string(1, '\x01')) == "\"\\u0001\"");
}

TEST_CASE("Sha256 produces stable cache keys") {
    CHECK(Sha256::hex("") ==
          "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(Sha256::hex("abc") ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(Sha256::hex(
              "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(Sha256::hex("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnh"
                      "ijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu") ==
          "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
}

TEST_CASE("resolveRelativeSubmoduleUrl resolves valid URLs and rejects escapes") {
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "./foo") ==
          "https://example.com/org/super.git/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../foo") ==
          "https://example.com/org/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../foo/") ==
          "https://example.com/org/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../../foo") ==
          "https://example.com/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super/",
                                      "../foo") ==
          "https://example.com/org/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "./") ==
          "https://example.com/org/super.git/");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../") ==
          "https://example.com/org/");
    CHECK(resolveRelativeSubmoduleUrl("ssh://git@example.com/org/super.git",
                                      "./foo") ==
          "ssh://git@example.com/org/super.git/foo");
    CHECK(resolveRelativeSubmoduleUrl("git@example.com:org/super.git",
                                      "../foo") == "git@example.com:org/foo");
    CHECK(resolveRelativeSubmoduleUrl("git@example.com:org/super.git",
                                      "../../foo") == "git@example.com:foo");
    CHECK(resolveRelativeSubmoduleUrl("/tmp/group/super-origin.git",
                                      "../foo") == "/tmp/group/foo");
    CHECK(resolveRelativeSubmoduleUrl("/tmp/group/super-origin.git",
                                      "../../foo") == "/tmp/foo");
    CHECK(resolveRelativeSubmoduleUrl("./super.git", "./foo") ==
          "super.git/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "foo") == "foo");
    CHECK(resolveRelativeSubmoduleUrl(
              "https://example.com/org/super.git",
              "https://other.example/foo.git") ==
          "https://other.example/foo.git");
    CHECK_THROWS_WITH_AS(
        resolveRelativeSubmoduleUrl("https://example.com/super.git",
                                    "../../foo"),
        "relative submodule URL escapes remote root: ../../foo",
        SextantError);
}

TEST_CASE("absoluteLocalSubmoduleUrl makes local sources absolute") {
    TempDir dir;
    CHECK(absoluteLocalSubmoduleUrl(dir.path(), "foo") ==
          (dir.path() / "foo").string());
    CHECK(absoluteLocalSubmoduleUrl(dir.path(), "../foo") ==
          (dir.path().parent_path() / "foo").string());
    CHECK(absoluteLocalSubmoduleUrl(dir.path(), "/tmp/group/foo") ==
          "/tmp/group/foo");
    CHECK(absoluteLocalSubmoduleUrl(dir.path(),
                                    "https://example.com/foo.git") ==
          "https://example.com/foo.git");
    CHECK(absoluteLocalSubmoduleUrl(dir.path(), "git@example.com:foo.git") ==
          "git@example.com:foo.git");
}

TEST_CASE("runCommand reports working directory failures") {
    TempDir dir;
    const fs::path missing = dir.path() / "missing";
    const CommandResult result = runCommand({"true"}, missing);
    CHECK(result.status == 127);
    CHECK(result.err.find("failed to enter " + missing.string()) !=
          std::string::npos);
}

TEST_CASE("submodule config and gitlink parsers read Git output") {
    const std::string configText =
        std::string("submodule.libs/foo.path\nlibs/foo") + '\0' +
        "submodule.libs/foo.url\n../foo" + '\0';
    const auto configs = parseSubmoduleConfig(configText);
    REQUIRE(configs.size() == 1);
    CHECK(configs.at("libs/foo").path == "libs/foo");
    CHECK(configs.at("libs/foo").url == "../foo");

    const std::string sha(40, 'a');
    const std::string indexText =
        std::string("100644 ") + std::string(40, 'b') + " 0\tREADME.md" +
        '\0' + "160000 " + sha + " 0\tlibs/foo" + '\0';
    const auto links = parseGitlinks(indexText);
    REQUIRE(links.size() == 1);
    CHECK(links[0].path == "libs/foo");
    CHECK(links[0].commit == sha);

    CHECK_THROWS_WITH_AS(
        parseGitlinks(std::string("160000 ") + sha + " 1\tlibs/foo"),
        "unmerged submodule entry: libs/foo", SextantError);
    CHECK_THROWS_WITH_AS(parseGitlinks(std::string("160000 ") + sha + " 0"),
                         "malformed gitlink index entry", SextantError);
    CHECK_THROWS_WITH_AS(parseSubmoduleConfig("submodule.sub.path"),
                         "malformed .gitmodules output", SextantError);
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

TEST_CASE("discoverSubprojects finds directories with tier1.sh") {
    TempDir dir;
    makeProject(dir.path(), "sloop");
    makeProject(dir.path(), "Catalyst");
    writeText(dir.path() / "docs" / "test" / "tier2.sh", "#!/bin/sh\n");
    writeText(dir.path() / "README.md", "readme\n");

    auto discovered = discoverSubprojects(dir.path());
    std::sort(discovered.begin(), discovered.end());
    CHECK(discovered == std::vector<std::string>{"Catalyst", "sloop"});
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

TEST_CASE("selectAllSubprojects discovers projects and fails when empty") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    CHECK(selectAllSubprojects(dir.path()) ==
          std::vector<std::string>{"Catalyst"});

    TempDir empty;
    CHECK_THROWS_WITH_AS(
        selectAllSubprojects(empty.path()),
        "no subprojects discovered (expected ./<name>/test/tier1.sh)",
        SextantError);
}

TEST_CASE("routePullRequest parses sorted stdin lines and skips repeats and lib") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    makeProject(dir.path(), "sloop");
    std::ostringstream err;
    const auto targets = routeText(
        "Catalyst/a.cpp\r\n"
        "Catalyst/b.cpp\n"
        "\n"
        "lib/SDL/README\n"
        "sloop/a.cpp\n"
        "sloop/b.cpp\n",
        dir.path(), err);
    CHECK(targets == std::vector<std::string>{"Catalyst", "sloop"});
    CHECK(err.str().empty());
}

TEST_CASE("routePullRequest handles warnings, lib-only, and empty stdin") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    makeProject(dir.path(), "sloop");
    const std::vector<std::string> projects = {"Catalyst", "sloop"};

    std::ostringstream rootErr;
    CHECK(sorted(routeText("README.md\n", dir.path(), rootErr)) == projects);
    CHECK(rootErr.str() ==
          "sextant: README.md: not under a subproject directory; selecting "
          "all subprojects\n");

    std::ostringstream absoluteErr;
    CHECK(sorted(routeText("/absolute\n", dir.path(), absoluteErr)) ==
          projects);
    CHECK(absoluteErr.str().find("/absolute") != std::string::npos);

    std::ostringstream unknownErr;
    CHECK(sorted(routeText("docs/guide.md\n", dir.path(), unknownErr)) ==
          projects);
    CHECK(unknownErr.str() ==
          "sextant: docs/guide.md: docs/test/tier1.sh does not exist; "
          "selecting all subprojects\n");

    std::ostringstream libErr;
    CHECK(routeText("lib/SDL/README\n", dir.path(), libErr).empty());
    CHECK(libErr.str().empty());

    std::ostringstream emptyErr;
    CHECK(sorted(routeText("", dir.path(), emptyErr)) == projects);
    CHECK(emptyErr.str().empty());

    std::ostringstream blankErr;
    CHECK(sorted(routeText("\n", dir.path(), blankErr)) == projects);
    CHECK(blankErr.str().empty());
}

TEST_CASE("routePullRequest fails when no projects exist for a warning") {
    TempDir dir;
    std::ostringstream err;
    CHECK_THROWS_WITH_AS(
        routeText("README.md\n", dir.path(), err),
        "no subprojects discovered (expected ./<name>/test/tier1.sh)",
        SextantError);
}

TEST_CASE("plan routes non-PR events and writes outputs") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    const fs::path output = dir.path() / "github-output";
    writeText(output, "existing=1\n");
    std::istringstream input("");
    std::ostringstream out;
    std::ostringstream err;
    const EnvLookup env =
        envFrom({{"EVENT_NAME", "release"}, {"GITHUB_OUTPUT", output.string()}});
    plan({dir.path(), env, input, out, err});
    CHECK(out.str() ==
          "sextant: event=release level=5 matrix=[\"Catalyst\"]\n");
    CHECK(err.str().empty());
    std::ifstream file(output);
    const std::string contents((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    CHECK(contents ==
          "existing=1\n"
          "matrix=[\"Catalyst\"]\n"
          "level=5\n"
          "has_work=true\n");
}

TEST_CASE("plan routes PRs from stdin, including empty selections") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    makeProject(dir.path(), "sloop");
    const fs::path output = dir.path() / "github-output";
    std::istringstream input("Catalyst/a.cpp\nsloop/b.cpp\n");
    std::ostringstream out;
    std::ostringstream err;
    const EnvLookup env = envFrom({{"EVENT_NAME", "pull_request"},
                                   {"PR_BASE_REF", "develop"},
                                   {"GITHUB_OUTPUT", output.string()}});
    plan({dir.path(), env, input, out, err});
    CHECK(out.str() ==
          "sextant: event=pull_request level=3 "
          "matrix=[\"Catalyst\",\"sloop\"]\n");
    std::ifstream file(output);
    const std::string contents((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    CHECK(contents ==
          "matrix=[\"Catalyst\",\"sloop\"]\nlevel=3\nhas_work=true\n");

    const fs::path emptyOutput = dir.path() / "github-output-empty";
    std::istringstream libInput("lib/SDL/README\n");
    std::ostringstream emptyOut;
    const EnvLookup emptyEnv =
        envFrom({{"EVENT_NAME", "pull_request"},
                 {"PR_BASE_REF", "develop"},
                 {"GITHUB_OUTPUT", emptyOutput.string()}});
    plan({dir.path(), emptyEnv, libInput, emptyOut, err});
    CHECK(emptyOut.str() ==
          "sextant: event=pull_request level=3 matrix=[]\n");
    std::ifstream emptyFile(emptyOutput);
    const std::string emptyContents(
        (std::istreambuf_iterator<char>(emptyFile)),
        std::istreambuf_iterator<char>());
    CHECK(emptyContents == "matrix=[]\nlevel=3\nhas_work=false\n");
}

TEST_CASE("plan reports configuration and output errors") {
    TempDir dir;
    writeText(dir.path() / "README.md", "readme\n");
    std::istringstream input("");
    std::ostringstream out;
    std::ostringstream err;

    EnvLookup noProjects =
        envFrom({{"EVENT_NAME", "release"},
                 {"GITHUB_OUTPUT", (dir.path() / "out").string()}});
    CHECK_THROWS_WITH_AS(
        plan({dir.path(), noProjects, input, out, err}),
        "no subprojects discovered (expected ./<name>/test/tier1.sh)",
        SextantError);

    makeProject(dir.path(), "Catalyst");
    EnvLookup noOutput = envFrom({{"EVENT_NAME", "release"}});
    CHECK_THROWS_WITH_AS(
        plan({dir.path(), noOutput, input, out, err}),
        "GITHUB_OUTPUT is not set", SextantError);

    EnvLookup outputIsDirectory =
        envFrom({{"EVENT_NAME", "release"},
                 {"GITHUB_OUTPUT", dir.path().string()}});
    const std::string expectedOpenError =
        "failed to open GITHUB_OUTPUT: " + dir.path().string();
    CHECK_THROWS_WITH_AS(
        plan({dir.path(), outputIsDirectory, input, out, err}),
        expectedOpenError.c_str(), SextantError);
}

TEST_CASE("runPlan returns success and reports caught exceptions") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    const fs::path output = dir.path() / "output";
    std::istringstream input("");
    std::ostringstream out;
    std::ostringstream err;
    const EnvLookup env =
        envFrom({{"EVENT_NAME", "release"}, {"GITHUB_OUTPUT", output.string()}});
    const int ok = runPlan(dir.path(), env, input, out, err);
    CHECK(ok == 0);
    CHECK(out.str() ==
          "sextant: event=release level=5 matrix=[\"Catalyst\"]\n");
    CHECK(err.str().empty());

    std::ostringstream failOut;
    std::ostringstream failErr;
    const EnvLookup failEnv = envFrom({{"EVENT_NAME", "push"}});
    const int failed =
        runPlan(dir.path(), failEnv, input, failOut, failErr);
    CHECK(failed == 1);
    CHECK(failOut.str().empty());
    CHECK(failErr.str() == "sextant: unsupported workflow event: \"push\"\n");

    const EnvLookup throwingEnv = [](const char *) -> std::string {
        throw 7;
    };
    std::ostringstream throwOut;
    std::ostringstream throwErr;
    CHECK_THROWS_AS(
        runPlan(dir.path(), throwingEnv, input, throwOut, throwErr), int);
}

TEST_CASE("runCli dispatches plan and validates commands") {
    TempDir dir;
    makeProject(dir.path(), "Catalyst");
    const fs::path output = dir.path() / "output";
    const EnvLookup env =
        envFrom({{"EVENT_NAME", "release"}, {"GITHUB_OUTPUT", output.string()}});
    std::istringstream input("");
    std::ostringstream out;
    std::ostringstream err;
    const std::string usage =
        "Usage: sextant <command>\n"
        "\n"
        "Commands:\n"
        "  plan         Determine CI tier and selected subprojects\n"
        "  submodules   Cache and initialize submodules\n";

    CHECK(runCli({"plan"}, dir.path(), env, input, out, err) == 0);
    CHECK(out.str() ==
          "sextant: event=release level=5 matrix=[\"Catalyst\"]\n");
    CHECK(err.str().empty());

    out.str("");
    CHECK(runCli({"--help"}, dir.path(), env, input, out, err) == 0);
    CHECK(out.str() == usage);
    CHECK(err.str().empty());

    out.str("");
    CHECK(runCli({}, dir.path(), env, input, out, err) == 1);
    CHECK(out.str().empty());
    CHECK(err.str() == usage);

    err.str("");
    CHECK(runCli({"bogus"}, dir.path(), env, input, out, err) == 1);
    CHECK(out.str().empty());
    CHECK(err.str() == "sextant: unknown command: bogus\n" + usage);

    err.str("");
    CHECK(runCli({"plan", "extra"}, dir.path(), env, input, out, err) == 1);
    CHECK(out.str().empty());
    CHECK(err.str() == "sextant: unexpected argument for plan: extra\n" +
                           usage);

    err.str("");
    CHECK(runCli({"submodules", "--store"}, dir.path(), env, input, out, err) ==
          1);
    CHECK(err.str() == "sextant: --store requires a path\n" + usage);

    err.str("");
    CHECK(runCli({"submodules", "--store", "a", "--store", "b"}, dir.path(),
                 env, input, out, err) == 1);
    CHECK(err.str() == "sextant: --store specified more than once\n" + usage);

    err.str("");
    CHECK(runCli({"submodules", "--bogus"}, dir.path(), env, input, out,
                 err) == 1);
    CHECK(err.str() ==
          "sextant: unexpected argument for submodules: --bogus\n" + usage);
}
