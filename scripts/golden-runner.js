#!/usr/bin/env node
import { execFileSync, spawnSync } from "node:child_process";
import {
  cpSync,
  existsSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  rmSync,
  writeFileSync,
} from "node:fs";
import { tmpdir } from "node:os";
import { dirname, isAbsolute, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { isDeepStrictEqual } from "node:util";

const here = dirname(fileURLToPath(import.meta.url));
export const defaultCasesPath = join(here, "..", "test", "golden", "cases.json");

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

function buildChildEnv(env, outputPath, unsetOutput) {
  const childEnv = { ...process.env };
  for (const key of ENV_KEYS) {
    delete childEnv[key];
  }
  Object.assign(childEnv, env);
  if (!unsetOutput) {
    childEnv.GITHUB_OUTPUT = outputPath;
  }
  return childEnv;
}

function fixtureKey(input) {
  const projects = [...(input.projects ?? [])].sort();
  const extraFiles = Object.entries(input.extraFiles ?? {}).sort(([left], [right]) =>
    left < right ? -1 : left > right ? 1 : 0,
  );
  return JSON.stringify({ projects, extraFiles, noGit: Boolean(input.noGit) });
}

function buildTemplate(input, parent, index) {
  const root = join(parent, `template-${index}`);
  mkdirSync(root);
  writeFile(root, "README.md", "# fixture\n");
  for (const [path, content] of Object.entries(input.extraFiles ?? {})) {
    writeFile(root, path, content);
  }
  for (const project of input.projects ?? []) {
    writeFile(root, `${project}/test/tier1.sh`, "#!/bin/sh\n");
  }

  let base = "";
  if (!input.noGit) {
    git(root, "init", "-q", "-b", "main");
    git(root, "add", "-A");
    git(root, "commit", "-q", "-m", "base");
    base = git(root, "rev-parse", "HEAD");
  }
  return { root, base };
}

export function createFixtureCache() {
  const parent = mkdtempSync(join(tmpdir(), "sextant-templates-"));
  const templates = new Map();
  return {
    get(input) {
      const key = fixtureKey(input);
      let template = templates.get(key);
      if (!template) {
        template = buildTemplate(input, parent, templates.size);
        templates.set(key, template);
      }
      return template;
    },
    cleanup() {
      rmSync(parent, { recursive: true, force: true });
    },
  };
}

function resolveCommandToken(token, invocationCwd) {
  if (!token.includes("/") || isAbsolute(token)) {
    return token;
  }
  const candidate = resolve(invocationCwd, token);
  return existsSync(candidate) ? candidate : token;
}

export function loadCases(casesPath = defaultCasesPath) {
  const { cases } = JSON.parse(readFileSync(casesPath, "utf8"));
  if (!Array.isArray(cases)) {
    throw new Error(`invalid golden cases file: ${casesPath}`);
  }
  const names = new Set();
  for (const testCase of cases) {
    if (names.has(testCase.name)) {
      throw new Error(`duplicate golden case: ${testCase.name}`);
    }
    names.add(testCase.name);
  }
  return cases;
}

export function runGoldenCase(
  testCase,
  {
    command,
    args = [],
    invocationCwd = process.cwd(),
    fixtureCache,
  },
) {
  const { input } = testCase;
  const cache = fixtureCache ?? createFixtureCache();
  const ownsCache = !fixtureCache;
  let parent;
  try {
    parent = mkdtempSync(join(tmpdir(), "sextant-golden-"));
    const template = cache.get(input);
    const root = join(parent, "repo");
    const outputPath = join(parent, "github-output");
    cpSync(template.root, root, { recursive: true });

    let base = template.base;
    let head = base;
    if (!input.noGit) {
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
      }
    }

    const env = resolveEnv(input.env, base, head);
    const childEnv = buildChildEnv(env, outputPath, input.unsetOutput);
    const resolvedCommand = resolveCommandToken(command, invocationCwd);
    const resolvedArgs = args.map((arg) => resolveCommandToken(arg, invocationCwd));
    const result = spawnSync(resolvedCommand, resolvedArgs, {
      cwd: root,
      encoding: "utf8",
      env: childEnv,
    });
    if (result.error) {
      throw new Error(`failed to run ${resolvedCommand}: ${result.error.message}`);
    }

    const actual = {
      exitCode: result.status,
      stdout: result.stdout,
      stderr: result.stderr,
    };
    if (existsSync(outputPath)) {
      actual.outputs = parseOutputs(outputPath);
    }
    return actual;
  } finally {
    if (parent) {
      rmSync(parent, { recursive: true, force: true });
    }
    if (ownsCache) {
      cache.cleanup();
    }
  }
}

function formatValue(value) {
  return value === undefined ? "<missing>" : JSON.stringify(value);
}

function mismatches(actual, expected) {
  const keys = new Set([...Object.keys(actual), ...Object.keys(expected)]);
  const lines = [];
  for (const key of keys) {
    if (!isDeepStrictEqual(actual[key], expected[key])) {
      lines.push(
        `  ${key}: expected ${formatValue(expected[key])}, got ${formatValue(actual[key])}`,
      );
    }
  }
  return lines;
}

export function runGoldenCases({
  command,
  args = [],
  casesPath = defaultCasesPath,
  stdout = process.stdout,
  stderr = process.stderr,
  invocationCwd = process.cwd(),
}) {
  const cases = loadCases(casesPath);
  const fixtureCache = createFixtureCache();
  let failed = 0;
  try {
    for (const testCase of cases) {
      let actual;
      try {
        actual = runGoldenCase(testCase, {
          command,
          args,
          invocationCwd,
          fixtureCache,
        });
      } catch (error) {
        failed += 1;
        stderr.write(`FAIL ${testCase.name}\n  ${error.message}\n`);
        continue;
      }
      const problems = mismatches(actual, testCase.expected);
      if (problems.length > 0) {
        failed += 1;
        stderr.write(`FAIL ${testCase.name}\n${problems.join("\n")}\n`);
      } else {
        stdout.write(`ok ${testCase.name}\n`);
      }
    }
  } finally {
    fixtureCache.cleanup();
  }
  stdout.write(`golden: ${cases.length - failed} passed, ${failed} failed\n`);
  return failed === 0;
}

function usage() {
  return "Usage: golden-runner [--cases <path>] <command> [args...]\n";
}

function parseCliArgs(argv) {
  let casesPath = defaultCasesPath;
  let index = 0;
  while (index < argv.length) {
    const arg = argv[index];
    if (arg === "--help" || arg === "-h") {
      return { help: true };
    }
    if (arg === "--cases") {
      if (index + 1 >= argv.length) {
        throw new Error("--cases requires a path");
      }
      casesPath = argv[index + 1];
      index += 2;
      continue;
    }
    if (arg === "--") {
      index += 1;
      break;
    }
    if (arg.startsWith("-")) {
      throw new Error(`unknown option: ${arg}`);
    }
    break;
  }
  if (index >= argv.length) {
    throw new Error("missing command");
  }
  return {
    casesPath,
    command: argv[index],
    args: argv.slice(index + 1),
  };
}

function main() {
  let options;
  try {
    options = parseCliArgs(process.argv.slice(2));
  } catch (error) {
    process.stderr.write(`${error.message}\n${usage()}`);
    process.exitCode = 2;
    return;
  }
  if (options.help) {
    process.stdout.write(usage());
    return;
  }
  if (!runGoldenCases(options)) {
    process.exitCode = 1;
  }
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  main();
}
