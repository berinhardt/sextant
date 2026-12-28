#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#define SEXTANT_TESTING
#include "../src/sextant.cpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <sstream>

int main(int argc, char *argv[]) {
    if (::getenv("SEXTANT_RUN_DOCTEST") != nullptr) {
        doctest::Context context;
        context.applyCommandLine(argc, argv);
        return context.run();
    }
    std::vector<std::string> args;
    for (int index = 1; index < argc; ++index) {
        args.emplace_back(argv[index]);
    }
    return runCli(args, fs::current_path(), envValue, std::cin, std::cout,
                  std::cerr);
}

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

TEST_CASE("string helpers handle boundaries and whitespace") {
    CHECK(startsWith("abc", "ab"));
    CHECK_FALSE(startsWith("abc", "abcd"));
    CHECK(endsWith("abc", "bc"));
    CHECK_FALSE(endsWith("abc", "abcd"));
    CHECK_FALSE(endsWith("abc", "bd"));
    CHECK(trimWhitespace(" \tabc \n") == "abc");
    CHECK(trimWhitespace("") == "");
    CHECK(trimWhitespace(" \t\n") == "");
}

TEST_CASE("splitNullSeparated handles terminated and unterminated records") {
    const std::string text =
        std::string("a") + '\0' + "b" + '\0' + "c";
    CHECK(splitNullSeparated(text) ==
          std::vector<std::string>{"a", "b", "c"});
    CHECK(splitNullSeparated("").empty());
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
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../") ==
          "https://example.com/org/");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../../") == "https://example.com/");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "../foo//") ==
          "https://example.com/org/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com", "./foo") ==
          "https://example.com/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com", "./") ==
          "https://example.com/");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super/",
                                      "../foo") ==
          "https://example.com/org/foo");
    CHECK(resolveRelativeSubmoduleUrl("ssh://git@example.com/org/super.git",
                                      "./foo") ==
          "ssh://git@example.com/org/super.git/foo");
    CHECK(resolveRelativeSubmoduleUrl("git@example.com:org/super.git",
                                      "../foo") == "git@example.com:org/foo");
    CHECK(resolveRelativeSubmoduleUrl("git@example.com:org/super.git",
                                      "../../foo") == "git@example.com:foo");
    CHECK(resolveRelativeSubmoduleUrl("git@example.com:org/super.git",
                                      "../") == "git@example.com:org/");
    CHECK(resolveRelativeSubmoduleUrl("git@example.com:super.git",
                                      "../foo") == "git@example.com:foo");
    CHECK(resolveRelativeSubmoduleUrl("host:path", "../foo") ==
          "host:foo");
    CHECK(resolveRelativeSubmoduleUrl("dir/a:b", "../foo") == "dir/foo");
    CHECK(resolveRelativeSubmoduleUrl(":weird/path", "../foo") ==
          ":weird/foo");
    CHECK(resolveRelativeSubmoduleUrl("/tmp/group/super-origin.git",
                                      "../foo") == "/tmp/group/foo");
    CHECK(resolveRelativeSubmoduleUrl("/tmp/group/super-origin.git",
                                      "../../foo") == "/tmp/foo");
    CHECK(resolveRelativeSubmoduleUrl("/tmp/group/super-origin.git/",
                                      "../foo") == "/tmp/group/foo");
    CHECK(resolveRelativeSubmoduleUrl("/tmp/group/super-origin.git", "./") ==
          "/tmp/group/super-origin.git/");
    CHECK(resolveRelativeSubmoduleUrl("/", "./foo") == "/foo");
    CHECK(resolveRelativeSubmoduleUrl("super.git", "../foo") == "foo");
    CHECK(resolveRelativeSubmoduleUrl("super.git", "../") == "");
    CHECK(resolveRelativeSubmoduleUrl("", "./foo") == "foo");
    CHECK(resolveRelativeSubmoduleUrl("./super.git", "./foo") ==
          "super.git/foo");
    CHECK(resolveRelativeSubmoduleUrl("././super.git", "./foo") ==
          "super.git/foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "foo") == "foo");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git", "") ==
          "");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git", ".") ==
          ".");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git", "..") ==
          "..");
    CHECK(resolveRelativeSubmoduleUrl("https://example.com/org/super.git",
                                      "ab") == "ab");
    CHECK(resolveRelativeSubmoduleUrl(
              "https://example.com/org/super.git",
              "https://other.example/foo.git") ==
          "https://other.example/foo.git");
    CHECK_THROWS_WITH_AS(
        resolveRelativeSubmoduleUrl("https://example.com/super.git",
                                    "../../foo"),
        "relative submodule URL escapes remote root: ../../foo",
        SextantError);
    CHECK_THROWS_WITH_AS(
        resolveRelativeSubmoduleUrl("https://example.com", "../foo"),
        "relative submodule URL escapes remote root: ../foo", SextantError);
}

TEST_CASE("URL helpers classify local and remote sources") {
    CHECK_FALSE(isLocalFilesystemUrl("https://example.com/foo.git"));
    CHECK_FALSE(isLocalFilesystemUrl("file:///tmp/foo.git"));
    CHECK_FALSE(isLocalFilesystemUrl("git@example.com:foo.git"));
    CHECK_FALSE(isLocalFilesystemUrl("git@example.com:org/foo.git"));
    CHECK_FALSE(isLocalFilesystemUrl("host:path"));
    CHECK(isLocalFilesystemUrl("/tmp/group/foo"));
    CHECK(isLocalFilesystemUrl("foo"));
    CHECK(isLocalFilesystemUrl("../foo"));
    CHECK(isLocalFilesystemUrl(":weird"));
    CHECK(isLocalFilesystemUrl("dir/a:b"));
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
    CHECK(absoluteLocalSubmoduleUrl(dir.path(), "file:///tmp/group/foo") ==
          "file:///tmp/group/foo");
}

TEST_CASE("isLocalSubmoduleRemote separates local and network remotes") {
    CHECK(isLocalSubmoduleRemote("/tmp/group/foo"));
    CHECK(isLocalSubmoduleRemote("../foo"));
    CHECK(isLocalSubmoduleRemote("foo"));
    CHECK(isLocalSubmoduleRemote("file:///tmp/group/foo"));
    CHECK_FALSE(isLocalSubmoduleRemote("https://example.com/foo.git"));
    CHECK_FALSE(isLocalSubmoduleRemote("ssh://git@example.com/foo.git"));
    CHECK_FALSE(isLocalSubmoduleRemote("git@example.com:org/foo.git"));
}

TEST_CASE("runCommand reports working directory failures") {
    TempDir dir;
    const fs::path missing = dir.path() / "missing";
    const CommandResult result = runCommand({"true"}, missing);
    CHECK(result.status == 127);
    CHECK(result.err.find("failed to enter " + missing.string()) !=
          std::string::npos);
}

TEST_CASE("runCommand reports execution and signal failures") {
    TempDir dir;
    const CommandResult missing = runCommand(
        {"sextant-test-no-such-command"}, dir.path());
    CHECK(missing.status == 127);
    CHECK(missing.err.find("failed to execute") != std::string::npos);

    const CommandResult signaled =
        runCommand({"sh", "-c", "kill -TERM $$"}, dir.path());
    CHECK(signaled.status == 128 + 15);
}

TEST_CASE("commandDetail falls back from stderr to stdout to status") {
    CommandResult result;
    result.status = 3;
    result.err = " error message \n";
    CHECK(commandDetail(result) == "error message");
    result.err = " \n\t";
    result.out = " output message \n";
    CHECK(commandDetail(result) == "output message");
    result.out = " ";
    CHECK(commandDetail(result) == "exit code 3");
}

TEST_CASE("prepareStore creates directories and reports invalid stores") {
    TempDir dir;
    const fs::path store = dir.path() / "store";
    const fs::path created = prepareStore(store);
    CHECK(created == fs::canonical(store));
    const fs::path file = dir.path() / "file";
    writeText(file, "not a directory\n");
    CHECK_THROWS_AS(prepareStore(file), SextantError);
    CHECK_THROWS_AS(prepareStore(file / "nested"), SextantError);
}

TEST_CASE("tempCachePath skips existing temporary directories") {
    TempDir dir;
    const fs::path cache = dir.path() / "cache.git";
    const fs::path first = tempCachePath(cache);
    CHECK(tempCachePath(cache) == first);
    writeText(first, "occupied\n");
    const fs::path second = tempCachePath(cache);
    CHECK(second != first);
    CHECK(endsWith(second.string(), ".1"));
    writeText(second, "occupied\n");
    const fs::path third = tempCachePath(cache);
    CHECK(third != second);
    CHECK(endsWith(third.string(), ".2"));
}

TEST_CASE("validateBareRepository and pinCommit report cache errors") {
    TempDir dir;
    const fs::path invalid = dir.path() / "invalid";
    fs::create_directories(invalid);
    CHECK_THROWS_WITH_AS(
        validateBareRepository(dir.path(), invalid),
        ("cache path is not a bare Git repository: " + invalid.string())
            .c_str(),
        SextantError);

    const fs::path bare = dir.path() / "bare.git";
    const CommandResult init =
        runGit(dir.path(), {"init", "--bare", "-q", bare.string()});
    REQUIRE(init.status == 0);
    CHECK_NOTHROW(validateBareRepository(dir.path(), bare));
    CHECK_THROWS_AS(pinCommit(dir.path(), bare, std::string(40, 'a')),
                    SextantError);

    const fs::path nonBare = dir.path() / "nonbare.git";
    const fs::path worktree = dir.path() / "work";
    const CommandResult separate = runGit(
        dir.path(), {"init", "-q", "--separate-git-dir", nonBare.string(),
                     worktree.string()});
    REQUIRE(separate.status == 0);
    CHECK_THROWS_WITH_AS(
        validateBareRepository(dir.path(), nonBare),
        ("cache path is not a bare Git repository: " + nonBare.string())
            .c_str(),
        SextantError);
}

TEST_CASE("FileLock reports lock file open failures") {
    TempDir dir;
    CHECK_THROWS_AS(FileLock(dir.path() / "missing" / "lock"),
                    SextantError);
}

TEST_CASE("loadSubmodules reports malformed metadata and resolves batches") {
    TempDir dir;
    const auto git = [&dir](std::vector<std::string> arguments) {
        const CommandResult result = runGit(dir.path(), arguments);
        CHECK(result.status == 0);
        return result;
    };
    git({"init", "-q", "--object-format=sha1", "-b", "main"});
    git({"config", "user.name", "Sextant Test"});
    git({"config", "user.email", "sextant@example.test"});
    git({"commit", "-q", "--allow-empty", "-m", "init"});
    const std::string sha(40, 'a');
    git({"update-index", "--add", "--cacheinfo", "160000," + sha + ",sub"});
    CHECK_THROWS_AS(loadSubmodules(dir.path(), ""), SextantError);

    writeText(dir.path() / ".gitmodules",
              "[submodule \"sub\"]\n\tpath = sub\n");
    CHECK_THROWS_WITH_AS(loadSubmodules(dir.path(), ""),
                         "submodule sub has no url in .gitmodules",
                         SextantError);

    writeText(dir.path() / ".gitmodules",
              "[submodule \"other\"]\n\tpath = other\n"
              "\turl = https://example.com/other.git\n");
    CHECK_THROWS_WITH_AS(loadSubmodules(dir.path(), ""),
                         "submodule sub is not listed in .gitmodules",
                         SextantError);

    writeText(dir.path() / ".gitmodules",
              "[submodule \"sub\"]\n\tpath = sub\n"
              "\turl = /tmp/group/foo\n");
    auto loaded = loadSubmodules(dir.path(), "");
    REQUIRE(loaded.size() == 1);
    CHECK(loaded[0].name == "sub");
    CHECK(loaded[0].url == "/tmp/group/foo");

    git({"update-index", "--add", "--cacheinfo",
         "160000," + sha + ",sub2"});
    writeText(dir.path() / ".gitmodules",
              "[submodule \"one\"]\n\tpath = sub\n\turl = ../a\n"
              "[submodule \"two\"]\n\tpath = sub2\n\turl = ../b\n");
    git({"remote", "add", "origin",
         "https://example.com/org/super.git"});
    auto batch = loadSubmodules(dir.path(), "");
    REQUIRE(batch.size() == 2);
    CHECK(batch[0].url == "https://example.com/org/a");
    CHECK(batch[1].url == "https://example.com/org/b");

    auto nested = loadSubmodules(
        dir.path(), "https://mirror.example/team/parent.git");
    REQUIRE(nested.size() == 2);
    CHECK(nested[0].url == "https://mirror.example/team/a");
    CHECK(nested[1].url == "https://mirror.example/team/b");

    writeText(dir.path() / ".gitmodules",
              "[submodule \"one\"]\n\tpath = sub\n\turl = .\n"
              "[submodule \"two\"]\n\tpath = sub2\n\turl = ..\n");
    auto shortUrls = loadSubmodules(dir.path(), "");
    REQUIRE(shortUrls.size() == 2);
    CHECK(shortUrls[0].url == dir.path().string());
    CHECK(shortUrls[1].url == dir.path().parent_path().string());

    writeText(dir.path() / ".gitmodules",
              "[submodule \"one\"]\n\tpath = sub\n\turl = ./a\n"
              "[submodule \"two\"]\n\tpath = sub2\n\turl = ab\n");
    auto mixedUrls = loadSubmodules(dir.path(), "");
    REQUIRE(mixedUrls.size() == 2);
    CHECK(mixedUrls[0].url == "https://example.com/org/super.git/a");
    CHECK(mixedUrls[1].url == (dir.path() / "ab").string());

    TempDir empty;
    const CommandResult init = runGit(empty.path(), {"init", "-q"});
    REQUIRE(init.status == 0);
    CHECK(loadSubmodules(empty.path(), "").empty());
}

TEST_CASE("defaultRemoteUrl selects branch remotes and reports errors") {
    TempDir dir;
    const auto git = [&dir](std::vector<std::string> arguments) {
        const CommandResult result = runGit(dir.path(), arguments);
        CHECK(result.status == 0);
        return result;
    };
    git({"init", "-q", "-b", "main"});
    git({"config", "user.name", "Sextant Test"});
    git({"config", "user.email", "sextant@example.test"});
    git({"commit", "-q", "--allow-empty", "-m", "init"});
    const std::string origin = "https://example.com/org/super.git";
    git({"remote", "add", "origin", origin});
    CHECK(defaultRemoteUrl(dir.path()) == origin);

    const std::string upstream = "git@example.com:org/upstream.git";
    git({"remote", "add", "upstream", upstream});
    git({"config", "branch.main.remote", "upstream"});
    CHECK(defaultRemoteUrl(dir.path()) == upstream);

    git({"config", "branch.main.remote", "."});
    CHECK(defaultRemoteUrl(dir.path()) == origin);
    git({"config", "branch.main.remote", ""});
    CHECK(defaultRemoteUrl(dir.path()) == origin);
    git({"config", "branch.main.remote", "missing"});
    CHECK_THROWS_WITH_AS(
        defaultRemoteUrl(dir.path()),
        "cannot determine default remote URL for relative submodule URLs",
        SextantError);
    git({"config", "branch.main.remote", "."});
    git({"config", "remote.origin.url", ""});
    CHECK_THROWS_WITH_AS(
        defaultRemoteUrl(dir.path()),
        "cannot determine default remote URL for relative submodule URLs",
        SextantError);
    git({"config", "remote.origin.url", origin});

    git({"checkout", "-q", "--detach"});
    CHECK(defaultRemoteUrl(dir.path()) == origin);
    git({"remote", "remove", "origin"});
    CHECK_THROWS_WITH_AS(
        defaultRemoteUrl(dir.path()),
        "cannot determine default remote URL for relative submodule URLs",
        SextantError);
}

TEST_CASE("submodule config and gitlink parsers read Git output") {
    std::string configText;
    const auto addConfig = [&configText](const std::string &key,
                                         const std::string &value) {
        if (!configText.empty()) {
            configText.push_back('\0');
        }
        configText += key + "\n" + value;
    };
    addConfig("other.key", "ignored");
    addConfig("submodule..path", "ignored");
    addConfig("submodule..url", "ignored");
    addConfig("submodule.libs/foo.branch", "main");
    addConfig("submodule.libs/foo.path", "old");
    addConfig("submodule.libs/foo.url", "../old");
    addConfig("submodule.libs/foo.path", "libs/foo");
    addConfig("submodule.libs/foo.url", "../foo");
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
    CHECK_THROWS_WITH_AS(
        parseGitlinks(std::string("160000 ") + sha + "\tlibs/foo"),
        "malformed gitlink index entry", SextantError);
    CHECK_THROWS_WITH_AS(
        parseGitlinks(std::string("160000 ") + sha + " 0 extra\tlibs/foo"),
        "malformed gitlink index entry", SextantError);
    CHECK_THROWS_WITH_AS(
        parseGitlinks(std::string("160000 ") + sha + " 0\t"),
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
    CHECK(computeLevel("release", "", "") == 4);
    CHECK(computeLevel("workflow_dispatch", "", "") == 4);
    CHECK(computeLevel("workflow_dispatch", "", "1") == 1);
    CHECK(computeLevel("workflow_dispatch", "", "4") == 4);
    CHECK(computeLevel("pull_request", "develop", "") == 3);
    CHECK(computeLevel("pull_request", "master", "") == 3);
    CHECK(computeLevel("pull_request", "stable", "") == 3);
    CHECK(computeLevel("pull_request", "feature/foo", "") == 2);

    CHECK_THROWS_WITH_AS(computeLevel("workflow_dispatch", "", "0"),
                         "invalid workflow_dispatch level: \"0\"",
                         SextantError);
    CHECK_THROWS_WITH_AS(computeLevel("workflow_dispatch", "", "5"),
                         "invalid workflow_dispatch level: \"5\"",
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
          "sextant: event=release level=4 matrix=[\"Catalyst\"]\n");
    CHECK(err.str().empty());
    std::ifstream file(output);
    const std::string contents((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    CHECK(contents ==
          "existing=1\n"
          "matrix=[\"Catalyst\"]\n"
          "level=4\n"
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
          "sextant: event=release level=4 matrix=[\"Catalyst\"]\n");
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
          "sextant: event=release level=4 matrix=[\"Catalyst\"]\n");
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

    err.str("");
    CHECK(runCli({"submodules", "--store=a", "--store=b"}, dir.path(), env,
                 input, out, err) == 1);
    CHECK(err.str() == "sextant: --store specified more than once\n" + usage);
}
