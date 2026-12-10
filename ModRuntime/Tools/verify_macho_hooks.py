#!/usr/bin/env python3
# Copyright (c) 2026 Nelaric Contributors
"""Run the Mach-O Hook witness check from the UBT post-build step."""

if __package__:
    from .Source.Platform.Target.Binary.verify_macho_hooks import main
    from .Source.Platform.Target.Binary.verify_macho_hooks import verify_target as verify_target
else:
    from Source.Platform.Target.Binary.verify_macho_hooks import main

if __name__ == "__main__":
    main()
