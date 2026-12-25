#!/usr/bin/env node
import { detect, formatError } from "../src/detect.js";

try {
  detect({
    root: process.cwd(),
    env: process.env,
    outputPath: process.env.GITHUB_OUTPUT,
  });
} catch (error) {
  console.error(`sextant: ${formatError(error)}`);
  process.exitCode = 1;
}
