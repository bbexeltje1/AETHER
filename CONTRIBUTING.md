# Contributing to AETHER: OUTPOST

## The workflow every change follows

```
implement → test → build → run → fix → document → commit
```

No step is optional. A feature that is not tested does not exist; a test that does
not run is not a test.

## Ground rules

1. **Engine stays reusable.** Gameplay (outposts, power, rovers) belongs in
   `Game/`. If `Engine/` needs to know about an outpost, the abstraction is wrong.
2. **No stubs to make the build pass.** If something is incomplete, say so in
   `ROADMAP.md` and return an honest error. Never replace working code with a
   placeholder.
3. **Never claim unverified success.** "Tests pass" requires a pasted `ctest`
   summary. "It renders" requires a screenshot or a measured frame time.
4. **Separate collision from render geometry.** Always.
5. **Physics is fixed-step.** Gameplay code receives `dt`; it never reads a clock.
6. **Configuration is data.** No magic number that a designer would want to change
   belongs in a `.cpp` file.
7. **Permissive licences only.** MIT/BSD/Zlib/BSL/Apache-2.0. No GPL/AGPL/SSPL
   without an approved ADR.

## Style

* C++20. `std::` explicitly; no `using namespace` in headers.
* Types: `f32`, `f64`, `i32`, `u32`, `u64`, `usize` from `Aether/Core/Platform.h`.
  Never bare `float`/`int` in public interfaces.
* Names: `snake_case` functions and variables, `PascalCase` types,
  `SCREAMING_SNAKE` constants, trailing `_` for private data members.
* Headers are self-contained and include what they use. Include order: own header,
  engine headers, third-party, standard library.
* `const` by default; functions that can be `const` are `const`.
* No exceptions across module boundaries. Serialization returns
  `bool` + `std::string* error`.
* Comments explain *why*. A comment that restates the code is deleted in review.

## Adding a dependency

Only after `Docs/OPEN_SOURCE_RESEARCH.md` has a row for it with a verified licence
file in-tree. Vendored, pinned, offline. GPL-class licences need explicit approval
first.

## Adding a gameplay system

1. Header in `Game/World/Include/Aether/Game/<Area>/`.
2. Source in `Game/World/Source/<Area>/`.
3. Add it to `Game/CMakeLists.txt`.
4. Tests in `Tests/Game/<Area>Tests.cpp`, tagged `[game][<area>]`.
5. Properties that designers would tune go in `Assets/Config/Aether.World.json`.
6. Versioned `serialize()`/`deserialize()` with error strings, plus a round-trip
   test and a corruption test.
7. Update `ROADMAP.md`, `CHANGELOG.md`, and an ADR if a real trade-off was made.

## Testing expectations

* Every public function has at least one test; every failure path has one too.
* Assert observable outcomes, not internals. "The light is unpowered after the
  cable is pulled" survives refactoring; "`buses_[1].powered == false`" does not.
* Deterministic: no wall-clock time, no dependence on test ordering, no relying on
  files outside the repository.
* Floating point comparisons use an explicit margin.

## Commit messages

```
<area>: <what changed, imperative, lower case>

Why this change was needed. What the previous behaviour was, if it was a bug.

Tests: which suite/case proves it.
```

Areas: `core`, `assets`, `physics`, `electrical`, `weather`, `terrain`, `game`,
`build`, `docs`, `ci`. Keep commits small and buildable; a commit that breaks
`ctest` is not acceptable on `main`.

## Reviews

A change is ready when: the build is clean with warnings as errors, all four
suites pass, new behaviour has tests, docs are updated, and no fabricated claims
appear in the description.

## Reporting a bug

Include: the command run, expected vs actual, and — for simulation bugs — the
config seed. Every simulation is deterministic from a seed, so a seed plus a step
count usually reproduces a bug exactly.
