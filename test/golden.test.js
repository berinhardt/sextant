import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { dirname, join } from "node:path";
import test, { after } from "node:test";
import { fileURLToPath } from "node:url";

import { formatError } from "../src/detect.js";
import {
  createFixtureCache,
  defaultCasesPath,
  loadCases,
  runGoldenCase,
} from "../scripts/golden-runner.js";

const here = dirname(fileURLToPath(import.meta.url));
const binPath = join(here, "..", "bin", "sextant-detect.js");
const pythonBinPath = join(here, "..", "bin", "sextant-detect.py");
const runnerPath = join(here, "..", "scripts", "golden-runner.js");
const buildCppPath = join(here, "..", "scripts", "build-cpp.sh");
const cppBinPath = join(here, "..", "build", "sextant-detect");
const cases = loadCases(defaultCasesPath);
const fixtureCache = createFixtureCache();
after(() => fixtureCache.cleanup());

for (const testCase of cases) {
  test(testCase.name, () => {
    const actual = runGoldenCase(testCase, {
      command: process.execPath,
      args: [binPath],
      fixtureCache,
    });
    assert.deepEqual(actual, testCase.expected);
  });
}

test("formatError formats non-Error values", () => {
  assert.equal(formatError("plain failure"), "plain failure");
});

test("golden runner CLI accepts a command", () => {
  const result = spawnSync(
    process.execPath,
    [runnerPath, "--cases", defaultCasesPath, process.execPath, binPath],
    { encoding: "utf8" },
  );
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, new RegExp(`golden: ${cases.length} passed, 0 failed\\n$`));
});

test("Python implementation passes the golden set", () => {
  const result = spawnSync(
    process.execPath,
    [runnerPath, "--cases", defaultCasesPath, "python3", pythonBinPath],
    { encoding: "utf8" },
  );
  assert.equal(result.status, 0, result.stderr);
  assert.match(result.stdout, new RegExp(`golden: ${cases.length} passed, 0 failed\\n$`));
});

test("C++ implementation passes the golden set", () => {
  const build = spawnSync("sh", [buildCppPath], { encoding: "utf8" });
  assert.equal(build.status, 0, build.stderr);
  const result = spawnSync(
    process.execPath,
    [runnerPath, "--cases", defaultCasesPath, cppBinPath],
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
