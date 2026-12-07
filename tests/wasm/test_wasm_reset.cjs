const createKronosModule = require("./build/kronos.cjs");

function assertSuccessful(result, context) {
  if (result.startsWith("Error:")) {
    throw new Error(`${context}: ${result}`);
  }
}

async function main() {
  // Program output reaches stdout through Module.print.
  const printed = [];
  const module = await createKronosModule({
    print: (line) => printed.push(line),
  });
  const init = module.cwrap("kronos_wasm_init", "number", []);
  const run = module.cwrap("kronos_wasm_run", "string", ["string"]);
  const resetRaw = module.cwrap("kronos_wasm_reset", "number", []);
  const reset = () => {
    if (resetRaw() !== 1) {
      throw new Error("WASM reset reported failure");
    }
  };
  const cleanup = module.cwrap("kronos_wasm_cleanup", null, []);

  if (init() !== 1) {
    throw new Error("WASM initialization failed");
  }

  assertSuccessful(
    run(
      "set typed_value to 42 as number\n" +
        "function saved with x:\n" +
        "    return x",
    ),
    "failed to create pre-reset state",
  );
  assertSuccessful(
    run("set before_reset to call saved with typed_value"),
    "pre-reset state was unusable",
  );

  reset();

  let result = run("print typed_value");
  if (!result.includes("Undefined variable 'typed_value'")) {
    throw new Error(`global survived reset: ${result}`);
  }

  result = run("call saved with 1");
  if (!result.includes("Undefined function 'saved'")) {
    throw new Error(`function survived reset: ${result}`);
  }

  assertSuccessful(run("set pi_copy to Pi"), "Pi was not restored by reset");

  for (let i = 0; i < 100; i += 1) {
    assertSuccessful(
      run(`set transient_${i} to ${i} as number`),
      `failed to create state before reset ${i}`,
    );
    reset();
    assertSuccessful(run("set pi_copy to Pi"), `reset ${i} did not restore Pi`);
  }

  // exit ends the session: later runs fail until reset clears it.
  assertSuccessful(
    run("import os\ncall os.exit with 7"),
    "exit was not a successful run",
  );
  for (const source of ['print "later"', "set to"]) {
    result = run(source);
    if (!result.startsWith("Error:") || !result.includes("status 7")) {
      throw new Error(`run after exit was accepted: ${result}`);
    }
  }
  reset();
  assertSuccessful(run("set pi_copy to Pi"), "reset did not clear exit");

  // JavaScript's Date maps years 0-99 to 1900-1999; local-time conversion
  // must keep them.
  for (const year of ["0001", "0099", "0100", "2026"]) {
    printed.length = 0;
    result = run(
      "import time\n" +
        `set stamp to call time.parse_date with "${year}-03-01", "%Y-%m-%d"\n` +
        'print call time.format_date with stamp, "%m-%d %j"\n' +
        "print call time.format_date with stamp, \"%Y\"",
    );
    assertSuccessful(result, `parse_date rejected year ${year}`);
    const [monthDay, formattedYear] = printed;
    if (Number(formattedYear) !== Number(year) || !monthDay?.startsWith("03-01")) {
      throw new Error(`year ${year} did not round-trip: ${printed.join(" | ")}`);
    }
    reset();
  }

  cleanup();
  console.log("WASM reset E2E passed");
}

main().catch((error) => {
  console.error(error);
  process.exit(1);
});
