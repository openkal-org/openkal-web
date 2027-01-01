// Reports of macOS about processes that crashed (.ips), as far as they say where and why: node crash.ts <report>...
import { readFileSync } from "node:fs";

for (const path of process.argv.slice(2)) {
  // A line about the report, and then the report.
  const text = readFileSync(path, "utf8");
  const { procName, captureTime, exception, termination, asi, faultingThread = 0, threads = [], usedImages = [] } =
    JSON.parse(text.slice(text.indexOf("\n")));
  console.log(`${procName} ended, ${captureTime}: ${JSON.stringify({ exception, termination, asi })}`);
  for (const { imageIndex, symbol, imageOffset, sourceFile, sourceLine } of (threads[faultingThread]?.frames ?? []).slice(0, 40))
    console.log(`  ${usedImages[imageIndex]?.name ?? "?"}  ${symbol ?? `+${imageOffset}`}${sourceFile ? `  ${sourceFile}:${sourceLine}` : ""}`);
}
