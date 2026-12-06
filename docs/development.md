# Build, test and release

Use CMake 3.21 or newer, Ninja, Make, Bash and tar. The pinned dependency and
toolchain selectors are in CMake and the build scripts. CLI tests also use
Python, jq and tmux. Lua verification uses Lua and LuaRocks.

## Native development

```sh
make build-cli
make test
make test-cli
make format-check
make clangd-check
```

Native builds share `build/debug`. Use `make help` for targeted tests,
instrumentation and release tasks. Run credentialed checks explicitly.

The [macOS diagnostics workflow](../.github/workflows/macos.yml) builds libcai
on Apple Silicon and runs the native unit tests and installed SDK checks.
Pushes to `feature/cai-agent` run it while the workflow is being introduced.
Manual dispatch becomes available once the workflow is on the default branch.
The local release workflow produces Darwin release artifacts with osxcross.

## Static Linux CLI

```sh
scripts/cpkt-toolchains.sh ensure x86_64-linux-musl
cmake --preset cai
cmake --build --preset cai
build/x86_64-linux-musl-release/cai --help
```

Use `cmake --list-presets` for supported library, CLI and target presets.
The default dependency mode uses pinned SDKs. Host mode uses installed
dependencies that meet CMake's version and ABI checks.

## SDK installation and release

Use `cmake --install` on a configured build with the intended SDK components.
Consumers use the installed CMake or pkg-config metadata. Use
`make package-verify` to check existing artifacts and the release targets
listed by `make help` for a release build. [Benchmarks](benchmarks.md)
