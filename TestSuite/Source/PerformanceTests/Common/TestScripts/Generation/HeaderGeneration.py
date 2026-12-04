# Copyright (c) 2026 Nelaric Contributors
import statistics
import time
from pathlib import Path

from Source.Infrastructure.Python.BuildEvidence import HostArtifacts
from Source.Infrastructure.Python.TestContext import expect_equal, output_of, read_json


def main():
    host = HostArtifacts()
    sample_times = []
    for label in ("Warmup", "First", "Second", "Third"):
        destination = Path.cwd() / label
        start = time.perf_counter()
        result = host.replay(destination)
        elapsed = time.perf_counter() - start
        output_of(result, "Clean MHT generation")
        manifest = read_json(destination / "TestSuite.generated-artifacts.json")
        expect_equal(
            manifest["contractHash"], host.manifest["contractHash"], "Measured generation produced the same contract"
        )
        if label != "Warmup":
            sample_times.append(elapsed)
    print(
        f"Measurement MHT generation of {len(host.exports())} APIs: "
        f"{statistics.median(sample_times):.3f}s median [{min(sample_times):.3f}, {max(sample_times):.3f}]"
    )


if __name__ == "__main__":
    main()
