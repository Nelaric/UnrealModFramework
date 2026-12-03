# Copyright (c) 2026 Nelaric Contributors
from Source.Infrastructure.Python.PackagingArchiveCases import expect_archive_case

expect_archive_case(__file__, case="MissingTargets", missing=("Win64-arm64", "Mac-arm64"))
