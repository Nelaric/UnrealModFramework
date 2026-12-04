# Copyright (c) 2026 Nelaric Contributors
import os
from pathlib import Path

from Source.Infrastructure.Python.TestContext import expect_equal
from Source.Infrastructure.Python.TestRunner import PreparationRequested, run_test


def request(stage):
    script = Path.cwd().resolve(strict=True) / "PreparationRequest.py"
    script.write_text(f"from pathlib import Path\nPath('.umf-prepare').write_text({stage!r})\nraise SystemExit(76)\n",
                      encoding="utf-8")
    return run_test(script, dict(os.environ))


for expected in ("FreshFixture-Pak-ModA", "ModFixture-IoStore-ContentOnly"):
    try:
        request(expected)
    except PreparationRequested as signal:
        expect_equal(signal.args, (expected,), "Dispatch each fixture prerequisite to shared preparation")
    else:
        raise AssertionError(f"The runner did not dispatch {expected}")

reason, result, _, _ = request("ModFixture-Pak-../Outside")
expect_equal((reason, result), ("Python exited with code 76.", "failed"), "An unsafe stage request is a test failure")
