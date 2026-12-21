# nochange

**Did that refactor actually change anything?**

`nochange` compiles the code before and after a change, normalizes the optimized LLVM IR of every function, and tells you which functions are identical after compilation and which really differ. String literals, constant tables and global initial values are compared too. Renames, reformatting, comment edits and helpers that get inlined drop out. A quietly changed `>` does not.

![nochange catching a one-character change hidden in a refactor](docs/demo.gif)

The demo is in [`examples/`](examples): three renames, an extracted helper and one `>` turned into `>=`. 26 source lines differ, and `nochange` points at the one function that behaves differently.

## Why

Large rewrites, whether by hand or by an AI tool, are hard to review line by line. Tests only catch what they cover. Comparing compiled output gives a different, cheap signal: the functions you can stop worrying about, and a short list to read closely.

## Quick start

Requires CMake, a C++20 compiler, Clang, and Python 3 (tests only). Linux is the tested platform.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure

build/nochange --before examples/before --after examples/after
# Comparing examples/before -> examples/after (-O2)
#
# changed (1):
#   count_over — stats.c (instructions 44 -> 44): instructions differ
#   ...
#   -%19 = icmp sgt <4 x i32> %17, %10
#   +%19 = icmp sge <4 x i32> %17, %10
#   ...
#
# added (0):
#
# removed (0):
#
# identical after compilation: 3
# system-header functions hidden: 0
# Summary: 4 functions; 1 changed, 0 added, 0 removed, 3 identical; 0 skipped files; 0 hidden system-header functions
```

On Arch Linux, [`packaging/aur/PKGBUILD`](packaging/aur/PKGBUILD) builds and installs the latest `master`:

```sh
cd packaging/aur && makepkg -si
```

Compare two git revisions from inside a repository:

```sh
nochange --before origin/main --after HEAD --exclude 'vendor/**' -- -Iinclude
```

Use it in CI: the exit code is 0 when nothing changed, 1 when functions changed, were added or removed, and 2 on error. That makes it a gate for pull requests that claim to be "no functional change".

### Pre-push hook

[`examples/pre-push`](examples/pre-push) blocks a push from a `refactor/*` branch when compiled code differs from `origin/main`. With `nochange` on your `PATH`:

```sh
cp examples/pre-push .git/hooks/pre-push && chmod +x .git/hooks/pre-push
```

Add `-- <compile flags>` to the command in the hook if your project needs them.

### GitHub code scanning

[`examples/upload-sarif.sh`](examples/upload-sarif.sh) compares two revisions and uploads the SARIF result with `gh`, with no workflow needed:

```sh
examples/upload-sarif.sh origin/main HEAD -- -Iinclude
```

Push the head commit first. Private repositories need GitHub code scanning enabled.

### Use with AI coding agents

An agent that can run shell commands can check its own refactors. Paste this into its instructions file:

```markdown
## Verifying refactors
After any change meant to be behavior-preserving, run this before committing:

    nochange --before HEAD --after . --exclude 'build/**' --json -- -Iinclude

(adjust the compile flags for this project)

- Exit 0: compiled code is identical.
- Exit 1: functions differ. Inspect them with `--diff` in place of `--json`, then fix each one or explain why the change is intended.
- Exit 2: the comparison failed. Don't claim the refactor is verified.

Don't use `--ignore` or `--exclude` to hide a changed function.
```

## Usage

```
nochange --before <dir|git-rev> --after <dir|git-rev>
         [--json | --markdown | --sarif] [--diff | --summary-only]
         [--keep-going] [--jobs N] [--include-system]
         [--include <glob>] [--exclude <glob>]
         [--opt-level 0..3] [--ignore <regex>]
         [-- <compile flags>]
```

- Directories are scanned for `.c`, `.cc`, `.cpp` and `.cxx` files. A `compile_commands.json` in either root supplies that tree's flags, and extra flags after `--` apply to both trees.
- A git revision (commit or tree) is archived into a temporary directory and removed afterward. Run `nochange` from inside the repository.
- Human output shows changed IR lines with brief context, source files, and instruction counts. `--diff` prints the full normalized IR diff for each changed function. `--json` prints a machine-readable summary with per-function file and instruction counts.
- Each changed function carries a short hint: `data differs`, `calls differ`, `same lines in a different order`, `only constants differ` or `instructions differ`. It is a triage aid, not an analysis. JSON has it as `reason`.
- Exported variables, constructor lists and file-level assembly are listed next to functions.
- `--summary-only` prints just the counts and any skipped files.
- `--markdown` prints a table for pull request comments (add `--diff` for IR diffs). `--sarif` prints SARIF 2.1.0 with one file-level result per changed, added or removed function.
- C++ names are demangled in human, Markdown and SARIF output. JSON names and `--ignore` use the compiler symbol. A name defined in several files is shown as `name [file]`.
- When either side is a git revision, a tree without its own `compile_commands.json` uses the one in the work tree root or its `build/` directory. Source and include paths are redirected into that revision. Paths the revision does not contain, such as generated headers, still come from the work tree, and a file missing from the database gets no flags from it.
- Compile flags apply from inside each tree, so a relative `-Iinclude` uses that revision's headers.
- `--jobs N` compiles up to N files at once (default: hardware concurrency; minimum 1). Output order and results are stable across job counts.
- System-header function definitions are hidden by default; `--include-system` shows them. Human and JSON summaries count hidden definitions across both trees. Functions defined in project headers remain visible.
- `--include` and `--exclude` are repeatable globs relative to each tree root (`*` and `?` stay within a directory, `**` crosses directories). Includes form a union and excludes win. There is no automatic vendor exclusion.
- `--keep-going` warns on stderr for each file that fails to compile and continues. The summary and JSON `summary.skipped` count those files, and a nonzero count means the comparison is incomplete. Without it, a compile failure exits 2.

## Example: cJSON releases

Library files only, compiled at `-O2`, comparing consecutive release tags:

| Release pair | Functions | Identical after compile | Changed | Added |
|---|---|---|---|---|
| 1.7.15 to 1.7.16 | 116 | 110 | 6 | 0 |
| 1.7.16 to 1.7.17 | 116 | 113 | 3 | 0 |
| 1.7.17 to 1.7.18 | 116 | 111 | 5 | 0 |
| 1.7.18 to 1.7.19 | 117 | 102 | 14 | 1 |

These are feature and bug-fix releases, not pure refactors, so this shows the tool working on real code rather than proving any release safe. On a whole repository, use `--include` or `--exclude` to skip vendored test code, or `--keep-going` to skip files that do not compile (the summary then reports them as skipped).

## Limitations

These follow from how the comparison works:

- IR equality is sufficient, not necessary, for equivalent behavior. Different IR can still behave identically, and the tool reports it as changed.
- Results hold for the Clang version, optimization level, target and compile flags used. To cover several build configurations, run once per set of flags.
- Each source file is compiled separately. Linking, link-time optimization and linked libraries are not compared.
- A macro that nothing expands and a template that nothing instantiates produce no code, so they are not compared. `nochange` warns when macros or templates in a header change.

Also worth knowing:

- Functions in a changed header that no source file emits are compiled on their own and compared if both sides have them. A header that does not compile on its own is reported on stderr and not checked this way.
- Debug metadata and compiler-inferred return ranges are stripped. Source-level contracts expressed only there are outside the comparison.
- Unused `static` code in source files is removed by the optimizer and does not appear.
- System-header detection uses Clang source locations and system include paths. Functions without a usable definition location remain visible.

[`tests/mutate.py`](tests/mutate.py) makes small edits to a C file and lists any that change the object file while `nochange` reports no change.
