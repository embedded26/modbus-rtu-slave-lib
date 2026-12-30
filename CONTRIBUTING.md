# Contributing

Thanks for your interest in improving this library. It is a small,
portfolio-quality embedded C project, but contributions are handled the
same way a production firmware library would expect.

## Development setup

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

or, without CMake:

```sh
make test
```

Both paths build with `-Wall -Wextra -Wpedantic -Wshadow -Werror`; a
change that introduces a new warning will fail CI.

## Coding style

This codebase follows the spirit (not the letter) of MISRA C:

- No dynamic memory allocation (`malloc`/`free`/etc.) anywhere in
  `src/` or `include/`.
- No recursion.
- All loops are bounded (a fixed, knowable upper iteration count).
- Explicit fixed-width types (`uint8_t`, `uint16_t`, ...) at module
  boundaries; avoid bare `int`/`char` for protocol fields.
- No function may block indefinitely other than through the transport
  the application supplies.

Please match the existing Doxygen-style `/** ... */` comment blocks on
public functions and types.

## Tests

Every new function code, exception path, or register-map behavior needs
a corresponding unit test in `test/`. Tests use the minimal Unity-style
harness vendored in `third_party/unity/` (see `test/test_helpers.h` for
the frame-building helpers used across the suite). Please keep tests
deterministic: use `mock_transport.h`'s fake clock rather than real
`sleep()` calls.

## Documentation

If you change the public API, the wire-format behavior, or add a
function code, update the relevant file(s) under `docs/` (in particular
`docs/api.md` and `docs/low-level-design.md`) in the same pull request.
Any Mermaid diagram you add or change should be validated before you
open the PR (see `docs/testing.md` for how the diagrams in this repo
are checked).

## Pull requests

Please run the full verification described in `docs/testing.md` before
opening a PR, and fill in the PR template's testing checklist honestly.

## Releases

1. Set the version in `CMakeLists.txt`, and name the "Unreleased" section of `CHANGELOG.md` after the version, with the date.
2. Write `docs/releases/vX.Y.Z.md`: what is new, how to upgrade, known limits.
3. Start the `Release` workflow on `main` without a version. That is a rehearsal and publishes nothing.
4. Start it again with the version. The workflow builds and checks everything and leaves a draft release.
5. Read the draft and publish it. That creates the tag `vX.Y.Z`.
