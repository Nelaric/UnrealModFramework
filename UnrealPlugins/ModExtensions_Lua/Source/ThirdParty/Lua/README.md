<!-- Copyright (c) 2026 Nelaric Contributors -->
# Lua 5.5.1

Source subset from [Lua.org](https://www.lua.org/ftp/lua-5.5.1.tar.gz), SHA-256
`1c4b4068d67061f2a2231ad2b5422e77acea1487ea9890f6320af614f4373dce`.
See LICENSE and the original notices in src. The private C++ translation unit follows
[onelua.c](https://github.com/lua/lua/blob/v5.5.1/onelua.c). It omits standalone tools,
the open-all helper, coroutine, debug, package, OS and IO libraries.

The included files incorporate the upstream [5.5.1 corrections](https://www.lua.org/bugs.html#5.5.1)
1–11 where applicable (including prerequisite 84f4a3763 for 11). Correction 12 concerns file IO,
which is not included. No local modifications to the interpreter sources.
