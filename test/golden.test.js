import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { dirname, join } from "node:path";
import test, { after, before } from "node:test";
import { fileURLToPath } from "node:url";

import {
  createFixtureCache,
  defaultCasesPath,
  loadCases,
  runGoldenCase,
} from "../scripts/golden-runner.js";

const here = dirname(fileURLToPath(import.meta.url));
const runnerPath = join(here, "..", "scripts", "golden-runner.js");
const buildCppPath = join(here, "..", "scripts", "build-cpp.sh");
const variants = [
  { name: "C++", binPath: join(here, "..", "build", "sextant-detect") },
  { name: "C++ streamed", binPath: join(here, "..", "build", "sextant-detect-stream") },
  {
    name: "C++ libgit2",
    binPath: join(here, "..", "build", "sextant-detect-libgit2"),
  },
  {
    name: "C++ libgit2 streamed",
    binPath: join(here, "..", "build", "sextant-detect-libgit2-stream"),
  },
];
const cases = loadCases(defaultCasesPath);
const fixtureCache = createFixtureCache();

before(() => {
  const build = spawnSync("sh", [buildCppPath], { encoding: "utf8" });
  assert.equal(build.status, 0, build.stderr);
});
after(() => fixtureCache.cleanup());

for (const variant of variants) {
  for (const testCase of cases) {
    test(`${variant.name}: ${testCase.name}`, () => {
      const actual = runGoldenCase(testCase, {
        command: variant.binPath,
        args: [],
        fixtureCache,
      });
      assert.deepEqual(actual, testCase.expected);
    });
  }
}

test("golden runner CLI accepts a command", () => {
  const result = spawnSync(
    process.execPath,
    [runnerPath, "--cases", defaultCasesPath, variants[0].binPath],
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
