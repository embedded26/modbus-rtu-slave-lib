# ADR-0003: CMake as primary build, plain Makefile as fallback, minimal vendored test harness

## Status
Accepted

## Context
Two separate build-tooling questions needed answers: (1) what build
system should be authoritative for a portable C library with a test
suite and examples, and (2) what C unit-test framework should the
suite use, given a goal of building fully offline (no network fetch
required) and with zero external runtime dependencies.

## Decision
**Build system.** CMake (>= 3.16) is the primary, fully-featured build:
a static library target, a CTest-integrated test suite (one executable
per test file, each individually registered), and the example/demo
executables, all controlled by simple `MODBUS_BUILD_TESTS` /
`MODBUS_BUILD_EXAMPLES` options. A plain `Makefile` is provided as a
genuinely-working alternative (not a stub) for environments without
CMake, using the same compiler warning flags, so it is exercised and
kept honest rather than left to rot.

**Test framework.** Rather than depending on CMake's `FetchContent` to
pull the real Unity framework from the network at configure time (which
would make the build fail in any offline/air-gapped CI runner or
container), this project vendors a small, self-written C test
micro-framework in `third_party/unity/` that follows the same
well-known assertion-macro naming conventions
(`TEST_ASSERT_EQUAL`, `RUN_TEST`, `UNITY_BEGIN`/`UNITY_END`) so test
files read in the familiar idiom, without taking on the dependency (or
license-provenance question) of vendoring upstream Unity's source
verbatim.

## Consequences
- `cmake -B build && cmake --build build && ctest --test-dir build`
  works with zero network access, in any container that has a C
  compiler and CMake installed.
- `make test` is a true second path to the same guarantee, verified in
  CI as its own job (`makefile-build`) rather than documented and
  left untested.
- The vendored harness supports only the subset of assertions this
  project's tests actually need (equality, boolean, NULL checks, memory
  comparison); a project needing the full upstream Unity feature set
  (e.g. its `setUp`/`tearDown` fixtures or floating-point assertion
  variants) would need to either extend `third_party/unity/` or switch
  to a `FetchContent`-based dependency -- an explicit, documented
  trade-off rather than a hidden limitation.
- Because each `test/test_*.c` file owns its own `main()`, a single
  compile error or crash in one file does not prevent CTest from still
  running and reporting the other test executables.
