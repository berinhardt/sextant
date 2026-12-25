import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import {
  existsSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  rmSync,
  writeFileSync,
} from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

import { detect, formatError } from "../src/detect.js";

const here = dirname(fileURLToPath(import.meta.url));
const binPath = join(here, "..", "bin", "sextant-detect.js");
const goldenPath = join(here, "golden", "cases.json");
const { cases } = JSON.parse(readFileSync(goldenPath, "utf8"));

const ENV_KEYS = [
  "EVENT_NAME",
  "PR_BASE_REF",
  "PR_BASE_SHA",
  "PR_HEAD_SHA",
  "INPUT_LEVEL",
  "GITHUB_OUTPUT",
];

function writeFile(root, relativePath, content) {
  const fullPath = join(root, relativePath);
  mkdirSync(dirname(fullPath), { recursive: true });
  writeFileSync(fullPath, content);
}

function git(root, ...args) {
  return execFileSync("git", args, {
    cwd: root,
    encoding: "utf8",
    env: {
      ...process.env,
      GIT_AUTHOR_NAME: "Golden",
      GIT_AUTHOR_EMAIL: "golden@example.com",
      GIT_COMMITTER_NAME: "Golden",
      GIT_COMMITTER_EMAIL: "golden@example.com",
    },
  }).trim();
}

function parseOutputs(path) {
  return Object.fromEntries(
    readFileSync(path, "utf8")
      .split("\n")
      .filter(Boolean)
      .map((line) => {
        const index = line.indexOf("=");
        return [line.slice(0, index), line.slice(index + 1)];
      }),
  );
}

function resolveEnv(env, base, head) {
  return Object.fromEntries(
    Object.entries(env ?? {}).map(([key, value]) => [
      key,
      value.replaceAll("$BASE", base).replaceAll("$HEAD", head),
    ]),
  );
}

function prepareRepo(t, input) {
  const parent = mkdtempSync(join(tmpdir(), "sextant-golden-"));
  t.after(() => rmSync(parent, { recursive: true, force: true }));
  const root = join(parent, "repo");
  mkdirSync(root);
  writeFile(root, "README.md", "# fixture\n");
  for (const [path, content] of Object.entries(input.extraFiles ?? {})) {
    writeFile(root, path, content);
  }
  for (const project of input.projects ?? []) {
    writeFile(root, `${project}/test/tier1.sh`, "#!/bin/sh\n");
  }

  let base = "";
  let head = "";
  if (!input.noGit) {
    git(root, "init", "-q", "-b", "main");
    git(root, "config", "user.name", "Golden");
    git(root, "config", "user.email", "golden@example.com");
    git(root, "add", "-A");
    git(root, "commit", "-q", "-m", "base");
    base = git(root, "rev-parse", "HEAD");
    for (const ref of input.originRefs ?? []) {
      git(root, "update-ref", `refs/remotes/origin/${ref}`, base);
    }
    if (input.changes && Object.keys(input.changes).length > 0) {
      for (const [path, content] of Object.entries(input.changes)) {
        writeFile(root, path, content);
      }
      git(root, "add", "-A");
      git(root, "commit", "-q", "-m", "change");
      head = git(root, "rev-parse", "HEAD");
    } else {
      head = base;
    }
  }

  return {
    root,
    outputPath: join(parent, "github-output"),
    env: resolveEnv(input.env, base, head),
  };
}

function runCase(t, testCase) {
  const { input, expected } = testCase;

  if (input.kind === "formatError") {
    const value = input.isError ? new Error(input.message) : input.value;
    assert.equal(formatError(value), expected.result);
    return;
  }

  const { root, outputPath, env } = prepareRepo(t, input);
  const kind = input.kind ?? "detect";

  if (kind === "cli") {
    const childEnv = { ...process.env };
    for (const key of ENV_KEYS) {
      delete childEnv[key];
    }
    Object.assign(childEnv, env);
    if (!input.unsetOutput) {
      childEnv.GITHUB_OUTPUT = outputPath;
    }
    const result = spawnSync(process.execPath, [binPath], {
      cwd: root,
      encoding: "utf8",
      env: childEnv,
    });

    assert.equal(result.status, expected.exitCode);
    assert.equal(result.stdout, expected.stdout);
    assert.equal(result.stderr, expected.stderr);
    if (expected.outputs) {
      assert.deepEqual(parseOutputs(outputPath), expected.outputs);
    } else {
      assert.equal(existsSync(outputPath), false);
    }
    return;
  }

  const warnings = [];
  const logs = [];
  let result;
  let failure;
  try {
    result = detect({
      root,
      env,
      outputPath: input.unsetOutput ? undefined : outputPath,
      warn: (message) => warnings.push(message),
      log: (message) => logs.push(message),
    });
  } catch (error) {
    failure = error;
  }

  if (expected.error !== undefined) {
    assert.ok(failure, `expected failure: ${expected.error}`);
    assert.equal(failure.message, expected.error);
    assert.deepEqual(warnings, []);
    assert.deepEqual(logs, []);
    assert.equal(existsSync(outputPath), false);
    return;
  }

  assert.equal(failure, undefined);
  assert.deepEqual(warnings, expected.warnings);
  assert.deepEqual(logs, expected.log);
  assert.deepEqual(parseOutputs(outputPath), expected.outputs);
  assert.equal(result.matrix, expected.outputs.matrix);
  assert.equal(String(result.level), expected.outputs.level);
  assert.equal(result.has_work, expected.outputs.has_work);
}

const names = new Set();
for (const testCase of cases) {
  assert.equal(names.has(testCase.name), false, `duplicate golden case: ${testCase.name}`);
  names.add(testCase.name);
  test(testCase.name, (t) => runCase(t, testCase));
}
