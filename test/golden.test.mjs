import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { dirname, join } from "node:path";
import test, { after, before } from "node:test";
import { fileURLToPath } from "node:url";

import {
  createFixtureCache,
  defaultCasesPath,
  loadCases,
  normalizeResult,
  runGoldenCase,
} from "../scripts/golden-runner.mjs";

const here = dirname(fileURLToPath(import.meta.url));
const runnerPath = join(here, "..", "scripts", "golden-runner.mjs");
const buildCppPath = join(here, "..", "scripts", "build-cpp.sh");
const coverageScriptPath = join(here, "..", "scripts", "test-cpp-coverage.sh");
const binPath = join(here, "..", "build", "sextant-detect");
const cases = loadCases(defaultCasesPath);
const fixtureCache = createFixtureCache();

before(() => {
  const build = spawnSync("sh", [buildCppPath], { encoding: "utf8" });
  assert.equal(build.status, 0, build.stderr);
});
after(() => fixtureCache.cleanup());

for (const testCase of cases) {
  test(testCase.name, () => {
    const actual = runGoldenCase(testCase, {
      command: binPath,
      args: [],
      fixtureCache,
    });
    assert.deepEqual(
      normalizeResult(actual),
      normalizeResult(testCase.expected),
    );
  });
}

test("C++ doctest suite passes with 100% coverage", () => {
  const result = spawnSync("sh", [coverageScriptPath], { encoding: "utf8" });
  assert.equal(result.status, 0, result.stdout + result.stderr);
  assert.match(result.stdout, /Status: SUCCESS!/);
  assert.match(result.stdout, /\d+\s+\d+\s+100%/);
});

test("golden runner CLI accepts a command", () => {
  const result = spawnSync(
    process.execPath,
    [runnerPath, "--cases", defaultCasesPath, binPath],
    { encoding: "utf8" },
  );
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, new RegExp(`golden: ${cases.length} passed, 0 failed\\n$`));
});

test("golden runner CLI reports failing command output", () => {
  const result = spawnSync(
    process.execPath,
    [runnerPath, process.execPath, "-e", "process.exit(0)"],
    { encoding: "utf8" },
  );
  assert.equal(result.status, 1);
  assert.match(result.stdout, new RegExp(`golden: 0 passed, ${cases.length} failed\\n$`));
  assert.match(result.stderr, /^FAIL release-runs-all-subprojects$/m);
});
