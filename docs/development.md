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

The [macOS diagnostics workflow](../.github/workflows/macos.yml) builds the
core SDK on Apple Silicon and checks native unit tests and installed SDK
consumers. Local releases build Darwin artifacts with osxcross. The application
owner and terminal CLI target Linux.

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

On x86_64 Linux, `make install` builds the static musl Release CLI and
the Release SDK for the host libc. The default prefix is `$HOME/.local`.
The CLI goes in `bin`, shared and static libraries in `lib`, headers in
`include`, and documentation and the manual page in `share`.

```sh
make install
PREFIX=/usr/local make install
make install PREFIX=/usr LIBDIR=lib64 DESTDIR="$PWD/build/stage"
```

Set `PREFIX`, `EXEC_PREFIX`, `BINDIR`, `LIBDIR`, `INCLUDEDIR`, `DATAROOTDIR`,
`DATADIR`, `DOCDIR` or `MANDIR` in the environment or on the Make command
line. Lowercase GNU spellings also work. Use an absolute prefix. Relative
directories resolve under that prefix. `DESTDIR` stages the installation
without changing the intended paths in the SDK metadata. Applications
linking the SDK also need its dependencies available to the loader.

Use `cmake --install` on a configured build with the intended SDK components.
Consumers use the installed CMake or pkg-config metadata. Use
`make package-verify` to check existing artifacts and the release targets
listed by `make help` for a release build. [Benchmarks](benchmarks.md)
