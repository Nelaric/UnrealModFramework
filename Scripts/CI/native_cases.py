# Copyright (c) 2026 Nelaric Contributors
"""Run independent native checks and keep diagnostics for every failure."""

import sys
import traceback


def run_cases(cases):
    results = {}
    failed = 0
    for name, function, *arguments in cases:
        print(f"Running {name}", flush=True)
        try:
            results[name] = function(*arguments)
        except (Exception, SystemExit):
            failed += 1
            print(f"Failed {name}", file=sys.stderr)
            traceback.print_exc()
    print(f"Total: {len(cases)}, Passed: {len(results)}, Errors: {failed}", flush=True)
    if failed:
        raise SystemExit(1)
    return results
