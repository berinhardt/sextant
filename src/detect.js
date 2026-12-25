import { spawnSync } from "node:child_process";
import { appendFileSync, readdirSync, statSync } from "node:fs";
import { join } from "node:path";

function runGit(root, args) {
  return spawnSync("git", args, {
    cwd: root,
    encoding: "utf8",
  });
}

function isFile(path) {
  try {
    return statSync(path).isFile();
  } catch {
    return false;
  }
}

export function discoverSubprojects(root) {
  return readdirSync(root, { withFileTypes: true })
    .filter((entry) => entry.isDirectory())
    .map((entry) => entry.name)
    .filter((name) => isFile(join(root, name, "test", "tier1.sh")))
    .sort();
}

export function computeLevel({ event, baseRef = "", inputLevel = "" }) {
  if (event === "release") {
    return 5;
  }
  if (event === "workflow_dispatch") {
    const raw = inputLevel === "" ? "5" : String(inputLevel);
    if (!/^[1-5]$/.test(raw)) {
      throw new Error(`invalid workflow_dispatch level: ${JSON.stringify(raw)}`);
    }
    return Number(raw);
  }
  if (event === "pull_request") {
    if (baseRef === "develop") return 3;
    if (baseRef === "master") return 4;
    return 2;
  }
  throw new Error(`unsupported workflow event: ${JSON.stringify(event)}`);
}

function diffFiles(root, base, head) {
  if (!base || !head || /^0+$/.test(base)) {
    return null;
  }
  for (const range of [[`${base}...${head}`], [base, head]]) {
    const result = runGit(root, [
      "-c",
      "core.quotepath=false",
      "diff",
      "--name-only",
      ...range,
    ]);
    if (result.status === 0) {
      return result.stdout.split(/\r?\n/).filter(Boolean);
    }
  }
  return null;
}

function routePullRequest({ root, subprojects, baseRef, baseSha, headSha, warn }) {
  let head = headSha;
  if (!head) {
    const result = runGit(root, ["rev-parse", "HEAD"]);
    if (result.status !== 0) {
      throw new Error(`git rev-parse HEAD failed: ${result.stderr.trim()}`);
    }
    head = result.stdout.trim();
  }

  let changed = diffFiles(root, baseSha, head);
  if (changed === null && baseRef) {
    const ancestor = runGit(root, ["rev-parse", "--verify", `origin/${baseRef}`]);
    if (ancestor.status === 0) {
      changed = diffFiles(root, ancestor.stdout.trim(), head);
    }
  }

  if (changed === null || changed.length === 0) {
    return [...subprojects];
  }

  const selected = new Set();
  for (const changedPath of changed) {
    const slash = changedPath.indexOf("/");
    if (slash <= 0) {
      warn(`sextant: ${changedPath}: not under a subproject directory; selecting all subprojects`);
      return [...subprojects];
    }
    const candidate = changedPath.slice(0, slash);
    if (candidate === "lib") {
      continue;
    }
    if (!subprojects.includes(candidate)) {
      warn(
        `sextant: ${changedPath}: ${candidate}/test/tier1.sh does not exist; selecting all subprojects`,
      );
      return [...subprojects];
    }
    selected.add(candidate);
  }

  return subprojects.filter((subproject) => selected.has(subproject));
}

export function formatError(error) {
  return error instanceof Error ? error.message : String(error);
}

export function writeOutputs(outputPath, values) {
  if (!outputPath) {
    throw new Error("GITHUB_OUTPUT is not set");
  }
  const content = Object.entries(values)
    .map(([key, value]) => `${key}=${value}\n`)
    .join("");
  appendFileSync(outputPath, content);
}

export function detect({
  root,
  env,
  outputPath,
  warn = (message) => console.warn(message),
  log = (message) => console.log(message),
}) {
  const event = env.EVENT_NAME || "";
  const baseRef = env.PR_BASE_REF || "";
  const baseSha = env.PR_BASE_SHA || "";
  const headSha = env.PR_HEAD_SHA || "";
  const inputLevel = env.INPUT_LEVEL || "";

  const level = computeLevel({ event, baseRef, inputLevel });

  const subprojects = discoverSubprojects(root);
  if (subprojects.length === 0) {
    throw new Error("no subprojects discovered (expected ./<name>/test/tier1.sh)");
  }

  const selected =
    event === "pull_request"
      ? routePullRequest({ root, subprojects, baseRef, baseSha, headSha, warn })
      : [...subprojects];

  const matrix = JSON.stringify(selected);
  const hasWork = selected.length > 0 ? "true" : "false";
  writeOutputs(outputPath, {
    matrix,
    level: String(level),
    has_work: hasWork,
  });
  log(`sextant: event=${event} level=${level} matrix=${matrix}`);
  return { matrix, level, has_work: hasWork, selected };
}
