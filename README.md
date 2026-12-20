# nochange

Compare optimized LLVM IR to find which C and C++ functions changed after a refactor.

## Build

Requires CMake, a C++20 compiler, Clang/Clang++, and Python 3 for tests.

```sh
cmake -S . -B /tmp/nochange-build
cmake --build /tmp/nochange-build
ctest --test-dir /tmp/nochange-build --output-on-failure
```

## Demo

```sh
mkdir -p before after
printf 'int f(int x) { int value=x+1; return value*2; }\n' > before/example.cpp
printf 'int f(int x) { int renamed=x+1; return renamed*2; }\n' > after/example.cpp
/tmp/nochange-build/nochange --before before --after after
# 1 functions: 1 identical after compilation, 0 changed, 0 added, 0 removed, 0 skipped files
```

`nochange --before <dir|git-rev> --after <dir|git-rev> [--json] [--diff] [--keep-going] [--include <glob>] [--exclude <glob>] [--opt-level 0..3] [--ignore <regex>] [-- <compile flags>]`

Directory inputs are scanned for `.c`, `.cc`, `.cpp`, and `.cxx` files. A `compile_commands.json` in either root supplies that tree's flags. Extra flags apply to both trees. Git revision inputs are archived from the current Git repository into temporary directories in the current directory and removed afterward. Run `nochange` from inside the repository when using a revision; the revision may be a commit or tree object. Exit codes: 0 for no changes, 1 for changed/added/removed functions, 2 for errors.

Repeat `--include` and `--exclude` to select paths relative to each tree root before compilation. `*` and `?` match within a directory; `**` matches across directories. Multiple includes form a union, and excludes take precedence. For example, `--exclude 'vendor/**'` skips vendored sources; there is no automatic vendor exclusion. `--keep-going` warns on stderr for each file that fails compilation and continues. The human summary and JSON `summary.skipped` count such files across both trees; a nonzero count means the comparison is incomplete. Without `--keep-going`, a compile failure exits 2.

## Example: cJSON releases

Library files only, compiled at `-O2`, comparing consecutive release tags:

| Release pair | Functions | Identical after compile | Changed | Added |
|---|---|---|---|---|
| 1.7.15 to 1.7.16 | 116 | 109 | 7 | 0 |
| 1.7.16 to 1.7.17 | 116 | 113 | 3 | 0 |
| 1.7.17 to 1.7.18 | 116 | 111 | 5 | 0 |
| 1.7.18 to 1.7.19 | 117 | 102 | 14 | 1 |

These are feature and bug-fix releases, not pure refactors, so this shows the tool working on real code rather than proving any release safe. On a whole repository, use `--include` or `--exclude` to skip vendored test code, or `--keep-going` to skip files that do not compile (the summary then reports them as skipped).

## Related work

[`tryhard-26/irdiff`](https://github.com/tryhard-26/irdiff) also diffs LLVM IR, to explain what changed. nochange answers a narrower question: which functions are identical after compilation, with exit codes for CI.

## Limitations

IR equality is sufficient, not necessary, for equivalent behavior. Different IR can still behave identically; the tool reports it as changed. Results are specific to the Clang version, optimization level, target, and compile flags. It compares emitted function definitions, not whole program behavior or linked libraries. It strips debug metadata and compiler-inferred return ranges; source-level contracts represented only in those annotations are outside the comparison. Functions optimized away by Clang do not appear in results. Cross-translation-unit optimization and conditional build selection are not modeled.
