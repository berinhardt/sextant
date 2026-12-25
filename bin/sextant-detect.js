#!/usr/bin/env node
import { detect } from "../src/detect.js";

try {
  detect({
    root: process.cwd(),
    env: process.env,
    outputPath: process.env.GITHUB_OUTPUT,
  });
} catch (error) {
  const message = error instanceof Error ? error.message : String(error);
  console.error(`sextant: ${message}`);
  process.exitCode = 1;
}
