import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { mkdtempSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

import {
  computeLevel,
  detect,
  discoverSubprojects,
  formatError,
  writeOutputs,
} from "../src/detect.js";

const binPath = join(dirname(fileURLToPath(import.meta.url)), "..", "bin", "sextant-detect.js");
const ZERO_SHA = "0".repeat(40);

function git(root, ...args) {
  return execFileSync("git", args, {
    cwd: root,
    encoding: "utf8",
    env: {
      ...process.env,
      GIT_AUTHOR_NAME: "Test",
      GIT_AUTHOR_EMAIL: "test@example.com",
      GIT_COMMITTER_NAME: "Test",
      GIT_COMMITTER_EMAIL: "test@example.com",
    },
  }).trim();
}

function writeFile(root, relativePath, content) {
  const fullPath = join(root, relativePath);
  mkdirSync(dirname(fullPath), { recursive: true });
  writeFileSync(fullPath, content);
}

function makeRepo({ projects = ["Catalyst", "SDL3MCP", "sloop"] } = {}) {
  const root = mkdtempSync(join(tmpdir(), "sextant-"));
  git(root, "init", "-q", "-b", "main");
  git(root, "config", "user.name", "Test");
  git(root, "config", "user.email", "test@example.com");
  writeFile(root, "README.md", "# fixture\n");
  for (const project of projects) {
    writeFile(root, `${project}/test/tier1.sh`, "#!/bin/sh\n");
    writeFile(root, `${project}/src/main.cpp`, "int main() { return 0; }\n");
  }
  git(root, "add", "-A");
  git(root, "commit", "-q", "-m", "base");
  const base = git(root, "rev-parse", "HEAD");
  return { root, base };
}

function commit(root, files, message = "change") {
  for (const [path, content] of Object.entries(files)) {
    writeFile(root, path, content);
  }
  git(root, "add", "-A");
  git(root, "commit", "-q", "-m", message);
  return git(root, "rev-parse", "HEAD");
}

function runDetect(root, env) {
  const outputPath = join(root, "..", `${Date.now()}-${Math.random().toString(16).slice(2)}.output`);
  const warnings = [];
  const logs = [];
  const result = detect({
    root,
    env,
    outputPath,
    warn: (message) => warnings.push(message),
    log: (message) => logs.push(message),
  });
  const raw = readFileSync(outputPath, "utf8");
  rmSync(outputPath, { force: true });
  const outputs = Object.fromEntries(
    raw
      .split("\n")
      .filter(Boolean)
      .map((line) => {
        const index = line.indexOf("=");
        return [line.slice(0, index), line.slice(index + 1)];
      }),
  );
  return { ...result, outputs, warnings, logs };
}

test("discovers top-level directories containing test/tier1.sh", (t) => {
  const { root } = makeRepo({ projects: ["sloop", "Catalyst"] });
  t.after(() => rmSync(root, { recursive: true, force: true }));
  mkdirSync(join(root, "docs", "test"), { recursive: true });
  writeFile(root, "docs/test/tier2.sh", "#!/bin/sh\n");
  writeFile(root, "notes.txt", "not a directory\n");

  assert.deepEqual(discoverSubprojects(root), ["Catalyst", "sloop"]);
});

test("formats Error and non-Error failures", () => {
  assert.equal(formatError(new Error("boom")), "boom");
  assert.equal(formatError("plain failure"), "plain failure");
});

test("writeOutputs requires GITHUB_OUTPUT", () => {
  assert.throws(() => writeOutputs("", { matrix: "[]" }), /GITHUB_OUTPUT is not set/);
  assert.throws(() => writeOutputs(undefined, { matrix: "[]" }), /GITHUB_OUTPUT is not set/);
});

test("computes levels from event and base branch", () => {
  assert.equal(computeLevel({ event: "pull_request", baseRef: "develop" }), 3);
  assert.equal(computeLevel({ event: "pull_request", baseRef: "master" }), 4);
  assert.equal(computeLevel({ event: "pull_request", baseRef: "feature/foo" }), 2);
  assert.equal(computeLevel({ event: "release" }), 5);
  assert.equal(computeLevel({ event: "workflow_dispatch", inputLevel: "4" }), 4);
  assert.equal(computeLevel({ event: "workflow_dispatch", inputLevel: "" }), 5);

  assert.throws(() => computeLevel({ event: "workflow_dispatch", inputLevel: "0" }), /invalid/);
  assert.throws(() => computeLevel({ event: "workflow_dispatch", inputLevel: "6" }), /invalid/);
  assert.throws(() => computeLevel({ event: "workflow_dispatch", inputLevel: "abc" }), /invalid/);
  assert.throws(() => computeLevel({ event: "push" }), /unsupported/);
});

test("routes a PR touching one subproject and writes outputs", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  const head = commit(root, { "sloop/src/main.cpp": "int main() { return 1; }\n" });

  const result = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: base,
    PR_HEAD_SHA: head,
  });

  assert.deepEqual(result.outputs, {
    matrix: JSON.stringify(["sloop"]),
    level: "3",
    has_work: "true",
  });
  assert.equal(result.warnings.length, 0);
});

test("routes multiple subprojects in discovery order", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  const head = commit(root, {
    "sloop/src/main.cpp": "1\n",
    "SDL3MCP/src/main.cpp": "2\n",
  });

  const result = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: base,
    PR_HEAD_SHA: head,
  });

  assert.equal(result.outputs.matrix, JSON.stringify(["SDL3MCP", "sloop"]));
  assert.equal(result.outputs.has_work, "true");
});

test("warns and selects all subprojects for a root-level or unknown path", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));

  const rootHead = commit(root, { "README.md": "changed\n" });
  const rootResult = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: base,
    PR_HEAD_SHA: rootHead,
  });
  assert.equal(rootResult.outputs.matrix, JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]));
  assert.equal(rootResult.warnings.length, 1);
  assert.match(rootResult.warnings[0], /README\.md/);

  const docsHead = commit(root, { "docs/guide.md": "guide\n" });
  const docsResult = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: rootHead,
    PR_HEAD_SHA: docsHead,
  });
  assert.equal(docsResult.outputs.matrix, JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]));
  assert.equal(docsResult.warnings.length, 1);
  assert.match(docsResult.warnings[0], /docs\/guide\.md/);
});

test("skips lib changes", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));

  const onlyLibHead = commit(root, { "lib/SDL/README": "submodule change\n" });
  const onlyLib = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: base,
    PR_HEAD_SHA: onlyLibHead,
  });
  assert.equal(onlyLib.outputs.matrix, "[]");
  assert.equal(onlyLib.outputs.has_work, "false");
  assert.equal(onlyLib.warnings.length, 0);

  const mixedHead = commit(root, {
    "lib/SDL/README": "submodule change 2\n",
    "Catalyst/src/main.cpp": "changed\n",
  });
  const mixed = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: onlyLibHead,
    PR_HEAD_SHA: mixedHead,
  });
  assert.equal(mixed.outputs.matrix, JSON.stringify(["Catalyst"]));
  assert.equal(mixed.outputs.has_work, "true");
});

test("uses HEAD when the PR head SHA is omitted", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  commit(root, { "sloop/src/main.cpp": "changed\n" });

  const result = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: base,
  });

  assert.equal(result.outputs.matrix, JSON.stringify(["sloop"]));
});

test("fails when git cannot resolve HEAD", (t) => {
  const root = mkdtempSync(join(tmpdir(), "sextant-nogit-"));
  t.after(() => rmSync(root, { recursive: true, force: true }));
  writeFile(root, "Catalyst/test/tier1.sh", "#!/bin/sh\n");

  assert.throws(
    () =>
      detect({
        root,
        env: { EVENT_NAME: "pull_request", PR_BASE_REF: "develop" },
        outputPath: join(root, "output"),
        warn: () => {},
        log: () => {},
      }),
    /git rev-parse HEAD failed/,
  );
});

test("selects all subprojects for an empty or unavailable diff", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));

  const empty = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: base,
    PR_HEAD_SHA: base,
  });
  assert.equal(empty.outputs.matrix, JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]));

  const missing = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: ZERO_SHA,
    PR_HEAD_SHA: base,
  });
  assert.equal(missing.outputs.matrix, JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]));

  const invalidBase = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: "deadbeef",
    PR_HEAD_SHA: base,
  });
  assert.equal(invalidBase.outputs.matrix, JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]));

  const noBaseRef = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_SHA: "deadbeef",
    PR_HEAD_SHA: base,
  });
  assert.equal(noBaseRef.outputs.matrix, JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]));
  assert.equal(noBaseRef.outputs.level, "2");
});

test("falls back to origin/<base_ref> when base SHA is unavailable", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  git(root, "update-ref", "refs/remotes/origin/develop", base);
  const head = commit(root, { "Catalyst/src/main.cpp": "changed\n" });

  const result = runDetect(root, {
    EVENT_NAME: "pull_request",
    PR_BASE_REF: "develop",
    PR_BASE_SHA: ZERO_SHA,
    PR_HEAD_SHA: head,
  });

  assert.equal(result.outputs.matrix, JSON.stringify(["Catalyst"]));
});

test("non-PR events run all subprojects at the computed level", (t) => {
  const { root } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));

  const release = runDetect(root, { EVENT_NAME: "release" });
  assert.deepEqual(release.outputs, {
    matrix: JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]),
    level: "5",
    has_work: "true",
  });

  const dispatch = runDetect(root, {
    EVENT_NAME: "workflow_dispatch",
    INPUT_LEVEL: "2",
  });
  assert.deepEqual(dispatch.outputs, {
    matrix: JSON.stringify(["Catalyst", "SDL3MCP", "sloop"]),
    level: "2",
    has_work: "true",
  });
});

test("fails when no subprojects are discovered or the event is unsupported", (t) => {
  const { root } = makeRepo({ projects: [] });
  t.after(() => rmSync(root, { recursive: true, force: true }));

  assert.throws(
    () => runDetect(root, { EVENT_NAME: "release" }),
    /no subprojects/,
  );
  assert.throws(
    () => runDetect(root, { EVENT_NAME: "push" }),
    /unsupported/,
  );
  assert.throws(
    () => runDetect(root, {}),
    /unsupported/,
  );
});

test("uses default logger and warning functions", (t) => {
  const { root, base } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  const head = commit(root, { "README.md": "changed\n" });
  const outputPath = join(root, "..", `${Date.now()}-logger.output`);
  t.after(() => rmSync(outputPath, { force: true }));

  const logs = [];
  const warnings = [];
  const originalLog = console.log;
  const originalWarn = console.warn;
  console.log = (message) => logs.push(message);
  console.warn = (message) => warnings.push(message);
  t.after(() => {
    console.log = originalLog;
    console.warn = originalWarn;
  });

  detect({
    root,
    env: {
      EVENT_NAME: "pull_request",
      PR_BASE_REF: "develop",
      PR_BASE_SHA: base,
      PR_HEAD_SHA: head,
    },
    outputPath,
  });

  assert.equal(logs.length, 1);
  assert.match(logs[0], /^sextant: event=pull_request level=3/);
  assert.equal(warnings.length, 1);
  assert.match(warnings[0], /README\.md/);
});

test("CLI reports errors", (t) => {
  const { root } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  const outputPath = join(root, "..", `${Date.now()}-cli-error.output`);

  const result = spawnSync(process.execPath, [binPath], {
    cwd: root,
    encoding: "utf8",
    env: { ...process.env, EVENT_NAME: "push", GITHUB_OUTPUT: outputPath },
  });
  t.after(() => rmSync(outputPath, { force: true }));

  assert.equal(result.status, 1);
  assert.match(result.stderr, /sextant: unsupported workflow event: "push"/);
  assert.equal(result.stdout, "");
});

test("CLI writes outputs to GITHUB_OUTPUT", (t) => {
  const { root } = makeRepo();
  t.after(() => rmSync(root, { recursive: true, force: true }));
  const outputPath = join(root, "..", `${Date.now()}-cli.output`);

  const result = spawnSync(process.execPath, [binPath], {
    cwd: root,
    encoding: "utf8",
    env: { ...process.env, EVENT_NAME: "release", GITHUB_OUTPUT: outputPath },
  });
  t.after(() => rmSync(outputPath, { force: true }));

  assert.equal(result.status, 0, result.stderr);
  const raw = readFileSync(outputPath, "utf8");
  assert.match(raw, /^matrix=\["Catalyst","SDL3MCP","sloop"\]$/m);
  assert.match(raw, /^level=5$/m);
  assert.match(raw, /^has_work=true$/m);
});
