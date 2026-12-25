#!/usr/bin/env node
import { resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { performance } from "node:perf_hooks";

import {
  createFixtureCache,
  defaultCasesPath,
  loadCases,
  runGoldenCase,
} from "./golden-runner.mjs";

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

export function benchmarkCases({
  command,
  args = [],
  casesPath = defaultCasesPath,
  invocationCwd = process.cwd(),
}) {
  const cases = loadCases(casesPath);
  const fixtureCache = createFixtureCache();
  const started = performance.now();
  try {
    for (const testCase of cases) {
      runGoldenCase(testCase, {
        command,
        args,
        invocationCwd,
        fixtureCache,
      });
    }
  } finally {
    fixtureCache.cleanup();
  }
  return { cases: cases.length, elapsedMs: performance.now() - started };
}

function main() {
  let options;
  try {
    options = parseCliArgs(process.argv.slice(2));
  } catch (error) {
    process.stderr.write(
      `${error.message}\nUsage: benchmark [--cases <path>] <command> [args...]\n`,
    );
    process.exitCode = 2;
    return;
  }
  if (options.help) {
    process.stdout.write(
      "Usage: benchmark [--cases <path>] <command> [args...]\n",
    );
    return;
  }
  const { cases, elapsedMs } = benchmarkCases(options);
  process.stdout.write(
    `benchmark: ${cases} cases in ${elapsedMs.toFixed(1)} ms\n`,
  );
}

if (
  process.argv[1] &&
  resolve(process.argv[1]) === fileURLToPath(import.meta.url)
) {
  main();
}
