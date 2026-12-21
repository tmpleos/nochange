import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

RV = pathlib.Path(sys.argv[1])
WORK = pathlib.Path(sys.argv[2])
sys.argv = sys.argv[:1]


class VerifierTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=WORK)
        self.addCleanup(self.temp.cleanup)
        self.root = pathlib.Path(self.temp.name)
        self.before = self.root / 'before'
        self.after = self.root / 'after'
        self.before.mkdir()
        self.after.mkdir()

    def run_rv(self, *args, env=None):
        return subprocess.run([str(RV), '--before', str(self.before), '--after', str(self.after), *args],
                              cwd=WORK, env=env, text=True, capture_output=True)

    def case(self, before, after, code, expected, *args):
        (self.before / 'case.cpp').write_text(before)
        (self.after / 'case.cpp').write_text(after)
        result = self.run_rv('--json', *args)
        self.assertEqual(result.returncode, code, result.stderr + result.stdout)
        payload = json.loads(result.stdout)
        self.assertEqual(payload['summary'], expected)
        self.assertEqual(sum(value for key, value in expected.items() if key not in ('skipped', 'hidden_system')),
                         len(payload['functions']))
        return result, payload

    def summary(self, identical=0, changed=0, added=0, removed=0, skipped=0, hidden_system=0):
        return {'identical-after-compile': identical, 'changed': changed,
                'added': added, 'removed': removed, 'skipped': skipped,
                'hidden_system': hidden_system}

    def test_keep_going_skips_broken_file_and_preserves_exit_codes(self):
        (self.before / 'broken.c').write_text('broken code!')
        (self.after / 'broken.c').write_text('broken code!')
        (self.before / 'case.cpp').write_text('int f() { return 1; }')
        (self.after / 'case.cpp').write_text('int f() { return 1; }')
        result = self.run_rv('--keep-going', '--json')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)['summary'], self.summary(identical=1, skipped=2))
        self.assertIn('warning: skipped before/broken.c', result.stderr)
        self.assertIn('warning: skipped after/broken.c', result.stderr)
        human = self.run_rv('--keep-going').stdout
        self.assertIn('skipped: before/broken.c (compilation failed)', human)
        self.assertIn('skipped: after/broken.c (compilation failed)', human)
        self.assertIn('2 skipped files', human)
        (self.after / 'case.cpp').write_text('int f() { return 2; }')
        changed = self.run_rv('--keep-going', '--json')
        self.assertEqual(changed.returncode, 1, changed.stderr)
        self.assertEqual(json.loads(changed.stdout)['summary'], self.summary(changed=1, skipped=2))

    def test_exclude_avoids_compiling_broken_file(self):
        for root in (self.before, self.after):
            (root / 'vendor').mkdir()
            (root / 'vendor' / 'broken.c').write_text('broken code!')
            (root / 'case.cpp').write_text('int f() { return 1; }')
        result = self.run_rv('--exclude', 'vendor/**', '--json')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)['summary'], self.summary(identical=1))

    def test_include_limits_scope(self):
        for root in (self.before, self.after):
            (root / 'broken.c').write_text('broken code!')
            (root / 'src').mkdir()
            (root / 'src' / 'good.cpp').write_text('int f() { return 1; }')
        result = self.run_rv('--include', 'src/**/*.cpp', '--json')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)['summary'], self.summary(identical=1))

    def test_broken_file_aborts_without_keep_going(self):
        (self.before / 'broken.c').write_text('broken code!')
        result = self.run_rv()
        self.assertEqual(result.returncode, 2)
        self.assertIn('nochange:', result.stderr)

    def test_rename_only(self):
        _, payload = self.case('int f(int x) { int value=x+1; return value*2; }',
                               'int f(int x) { int renamed=x+1; return renamed*2; }',
                               0, self.summary(identical=1))
        self.assertEqual(payload['functions'][0]['status'], 'identical-after-compile')

    def test_extract_and_inline_at_o2(self):
        self.case('int f(int x) { return (x+1)*2; }',
                  'static inline int helper(int n) { return n+1; } int f(int x) { return helper(x)*2; }',
                  0, self.summary(identical=1), '--opt-level', '2')

    def test_logic_change_and_diff(self):
        self.case('int f(int x) { return x+1; }', 'int f(int x) { return x+2; }',
                  1, self.summary(changed=1))
        result = self.run_rv('--diff')
        self.assertEqual(result.returncode, 1)
        self.assertIn('--- before/', result.stdout)
        self.assertIn('+++ after/', result.stdout)
        human = self.run_rv()
        self.assertIn('changed (1):', human.stdout)
        self.assertIn('— case.cpp (instructions 2 -> 2)', human.stdout)
        self.assertIn('-%1 = add nsw i32 %0, 1', human.stdout)
        self.assertIn('+%1 = add nsw i32 %0, 2', human.stdout)
        self.assertNotIn('--- before/', human.stdout)
        self.assertIn('identical after compilation: 0', human.stdout)
        self.assertIn('Summary: 1 functions;', human.stdout)
        self.assertIn(str(self.before), human.stdout)
        self.assertIn('(-O2)', human.stdout)

    def test_json_file_and_instruction_counts(self):
        _, payload = self.case('int f() { return 1; }', 'int f() { return 2; }',
                               1, self.summary(changed=1))
        fn = payload['functions'][0]
        self.assertEqual(fn['file'], 'case.cpp')
        self.assertGreater(fn['instructions_before'], 0)
        self.assertGreater(fn['instructions_after'], 0)
        self.assertIn('name', fn)
        self.assertIn('status', fn)

    def test_no_ansi_when_piped_or_no_color(self):
        (self.before / 'case.cpp').write_text('int f() { return 1; }')
        (self.after / 'case.cpp').write_text('int f() { return 2; }')
        self.assertNotIn('\x1b[', self.run_rv().stdout)
        env = dict(os.environ, NO_COLOR='1')
        self.assertNotIn('\x1b[', self.run_rv(env=env).stdout)
        master, slave = os.openpty()
        try:
            process = subprocess.Popen([str(RV), '--before', str(self.before), '--after', str(self.after)],
                                       cwd=WORK, env=env, stdout=slave, stderr=subprocess.PIPE)
            os.close(slave)
            slave = None
            chunks = []
            while True:
                try:
                    chunk = os.read(master, 4096)
                except OSError:
                    break
                if not chunk:
                    break
                chunks.append(chunk)
            process.wait()
            self.assertEqual(process.returncode, 1)
            self.assertNotIn(b'\x1b[', b''.join(chunks))
        finally:
            os.close(master)
            if slave is not None:
                os.close(slave)

    def test_operand_swap(self):
        self.case('int f(int a, int b) { return a-b; }',
                  'int f(int a, int b) { return b-a; }',
                  1, self.summary(changed=1))

    def test_added_and_removed(self):
        _, payload = self.case('int old_fn() { return 1; }',
                               'int new_fn() { return 1; }',
                               1, self.summary(added=1, removed=1))
        self.assertEqual({f['status'] for f in payload['functions']}, {'added', 'removed'})
        self.assertEqual({f['file'] for f in payload['functions']}, {'case.cpp'})
        self.assertEqual([f['instructions_before'] for f in payload['functions'] if f['status'] == 'added'], [0])
        self.assertEqual([f['instructions_after'] for f in payload['functions'] if f['status'] == 'removed'], [0])

    def test_ignore(self):
        self.case('int f() { return 1; }', 'int f() { return 2; }',
                  0, self.summary(), '--ignore', 'f')

    def test_error_exit_code(self):
        result = subprocess.run([str(RV), '--opt-level', '9'], text=True, capture_output=True)
        self.assertEqual(result.returncode, 2)
        self.assertIn('opt level must be 0..3', result.stderr)

    def test_invalid_git_revision_is_error(self):
        (self.after / 'case.cpp').write_text('int f() { return 7; }')
        result = subprocess.run([str(RV), '--before', 'missing-revision-for-nochange-test',
                                 '--after', str(self.after)], cwd=WORK,
                                text=True, capture_output=True)
        self.assertEqual(result.returncode, 2, result.stderr + result.stdout)
        self.assertIn('nochange:', result.stderr)

    def test_compile_database(self):
        (self.before / 'case.cpp').write_text('int f() { return VALUE; }')
        (self.after / 'case.cpp').write_text('int f() { return 7; }')
        (self.before / 'compile_commands.json').write_text(json.dumps([
            {'directory': str(self.before), 'file': 'case.cpp',
             'arguments': ['clang++', '-DVALUE=7', '-c', 'case.cpp']}
        ]))
        result = self.run_rv()
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)

    def test_jobs_validation(self):
        for value in ('0', '-1', 'abc', '999999999999999999999999'):
            result = self.run_rv('--jobs', value)
            self.assertEqual(result.returncode, 2)
            self.assertIn('jobs must be a positive integer', result.stderr)

    def test_parallel_matches_serial(self):
        for root in (self.before, self.after):
            (root / 'a.cpp').write_text('int f() { return 1; }')
            (root / 'b.cpp').write_text('int f() { return 2; }')
            (root / 'bad.cpp').write_text('broken code!')
        (self.after / 'a.cpp').write_text('int f() { return 3; }')
        for extra in (('--json',), ('--diff',)):
            serial = self.run_rv('--jobs', '1', '--keep-going', *extra)
            parallel = self.run_rv('--jobs', '4', '--keep-going', *extra)
            self.assertEqual((serial.returncode, serial.stdout, serial.stderr),
                             (parallel.returncode, parallel.stdout, parallel.stderr))

    def test_system_header_filter_and_project_header(self):
        for root in (self.before, self.after):
            (root / 'own.h').write_text('inline int own() { return 1; }')
            (root / 'case.cpp').write_text(
                '#include <vector>\n#include <string>\n#include "own.h"\n'
                'int f() { std::vector<std::string> v; v.push_back("x"); return own() + v.size(); }\n')
        (self.after / 'own.h').write_text('inline int own() { return 2; }')
        base = self.run_rv('--json', '--opt-level', '0')
        full = self.run_rv('--json', '--opt-level', '0', '--include-system')
        self.assertEqual(base.returncode, 1, base.stderr)
        self.assertEqual(full.returncode, 1, full.stderr)
        filtered = json.loads(base.stdout)
        unfiltered = json.loads(full.stdout)
        self.assertGreater(filtered['summary']['hidden_system'], 0)
        self.assertEqual(unfiltered['summary']['hidden_system'], 0)
        self.assertGreater(len(unfiltered['functions']), len(filtered['functions']))
        own = [f for f in filtered['functions'] if 'own' in f['name']]
        self.assertEqual(len(own), 1)
        self.assertEqual(own[0]['status'], 'changed')
        self.assertEqual(own[0]['file'], 'own.h')
        self.assertIn('system-header functions hidden', self.run_rv('--opt-level', '0').stdout)

    def test_git_tree_input(self):
        # Use a private throwaway repository so the test never depends on the caller's cwd.
        repo = self.root / 'gitrepo'
        repo.mkdir()
        env = dict(os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_SYSTEM=os.devnull)
        subprocess.run(['git', 'init', '-q'], cwd=repo, check=True, env=env)
        source = b'int f() { return 7; }\n'
        blob = subprocess.run(['git', 'hash-object', '-w', '--stdin'], input=source, cwd=repo,
                              capture_output=True, check=True, env=env).stdout.decode().strip()
        tree = subprocess.run(['git', 'mktree'], input=f'100644 blob {blob}\tcase.cpp\n', cwd=repo,
                              text=True, capture_output=True, check=True, env=env).stdout.strip()
        (self.after / 'case.cpp').write_bytes(source)
        result = subprocess.run([str(RV), '--before', tree, '--after', str(self.after), '--json'],
                                cwd=repo, env=env, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(json.loads(result.stdout)['summary'], self.summary(identical=1))

    def test_relative_flags_resolve_inside_each_tree(self):
        for root, value in ((self.before, 1), (self.after, 2)):
            (root / 'include').mkdir()
            (root / 'include' / 'v.h').write_text(f'#define V {value}')
            (root / 'case.c').write_text('#include <v.h>\nint f(void) { return V; }')
        result = self.run_rv('--json', '--', '-Iinclude')
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(json.loads(result.stdout)['summary'], self.summary(changed=1))

    def test_duplicate_names_pair_by_file(self):
        for root in (self.before, self.after):
            (root / 'b.c').write_text('int main(void) { return 2; }')
        (self.after / 'a.c').write_text('int main(void) { return 1; }')
        result = self.run_rv('--json')
        self.assertEqual({f['name']: f['status'] for f in json.loads(result.stdout)['functions']},
                         {'main [a.c]': 'added', 'main [b.c]': 'identical-after-compile'})

    def write_change(self):
        (self.before / 'case.cpp').write_text('namespace n { int f(int x) { return x + 1; } }')
        (self.after / 'case.cpp').write_text('namespace n { int f(int x) { return x + 2; } }')

    def test_demangled_names(self):
        self.write_change()
        self.assertIn('n::f(int)', self.run_rv().stdout)

    def test_summary_only(self):
        self.write_change()
        human = self.run_rv('--summary-only')
        self.assertEqual(human.returncode, 1)
        self.assertIn('1 changed', human.stdout)
        self.assertNotIn('n::f', human.stdout)
        payload = json.loads(self.run_rv('--summary-only', '--json').stdout)
        self.assertEqual(list(payload), ['summary'])

    def test_markdown(self):
        self.write_change()
        result = self.run_rv('--markdown')
        self.assertEqual(result.returncode, 1)
        self.assertIn('| changed | `n::f(int)` | `case.cpp` |', result.stdout)

    def test_sarif(self):
        self.write_change()
        result = self.run_rv('--sarif')
        self.assertEqual(result.returncode, 1)
        run = json.loads(result.stdout)['runs'][0]
        self.assertEqual([r['ruleId'] for r in run['results']], ['changed'])
        location = run['results'][0]['locations'][0]['physicalLocation']
        self.assertEqual(location['artifactLocation']['uri'], 'case.cpp')
        self.assertEqual(location['region']['startLine'], 1)

    def test_conflicting_formats(self):
        for args in (('--json', '--sarif'), ('--diff', '--summary-only'), ('--sarif', '--summary-only')):
            self.assertEqual(self.run_rv(*args).returncode, 2)

    def test_short_string_names(self):
        for root, value in ((self.before, 1), (self.after, 2)):
            (root / 'case.cpp').write_text(
                f'#include <string>\nint f(const std::string &s) {{ return s.size() + {value}; }}')
        self.assertIn('f(std::string const&)', self.run_rv().stdout)

    def test_special_characters_in_file_names(self):
        name = 'sp \u00fc"q\\b.c'
        (self.before / name).write_text('int f(void) { return 1; }')
        (self.after / name).write_text('int f(void) { return 2; }')
        payload = json.loads(self.run_rv('--json').stdout)
        self.assertEqual(payload['functions'][0]['file'], name)
        sarif = json.loads(self.run_rv('--sarif').stdout)
        location = sarif['runs'][0]['results'][0]['locations'][0]['physicalLocation']
        self.assertEqual(location['artifactLocation']['uri'], 'sp%20%C3%BC%22q%5Cb.c')

    def test_changed_data_is_not_identical(self):
        cases = [
            ('#include <stdio.h>\nvoid f(void){puts("abc");}', 'abc', 'abd'),
            ('static const int t[3]={1,2,3}; int f(int i){return t[i];}', '2,3', '2,4'),
            ('int g = 1;', '= 1', '= 2'),
            ('__attribute__((constructor)) static void c(void){} void f(void){}',
             '__attribute__((constructor)) ', ''),
        ]
        for code, old, new in cases:
            with self.subTest(code=code):
                (self.before / 'case.c').write_text(code)
                (self.after / 'case.c').write_text(code.replace(old, new))
                result = self.run_rv('--json')
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)

    def test_unused_header_code(self):
        def write(root, header, name='x.h'):
            (root / name).write_text(header)
        for root in (self.before, self.after):
            (root / 'case.c').write_text('#include "x.h"\nint f(void){return 0;}')
        write(self.before, 'static inline int u(int x){return x+1;}')
        write(self.after, 'static inline int u(int x){return x+2;}')
        changed = self.run_rv()
        self.assertEqual(changed.returncode, 1, changed.stdout + changed.stderr)
        self.assertIn('u \u2014 x.h', changed.stdout)
        # Comments, a renamed local and a new unused helper compile to nothing.
        write(self.after, '// note\nstatic inline int u(int y){return y+1;}\nstatic inline int n(void){return 9;}')
        same = self.run_rv()
        self.assertEqual(same.returncode, 0, same.stdout + same.stderr)
        self.assertEqual(same.stderr, '')
        write(self.before, '#define K 1')
        write(self.after, '#define K 2')
        macro = self.run_rv()
        self.assertIn('Unused ones are not checked', macro.stderr)

    def test_header_only_library(self):
        (self.before / 'x.hpp').write_text('inline int u(int x){return x+1;}')
        (self.after / 'x.hpp').write_text('inline int u(int x){return x+2;}')
        result = self.run_rv()
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)

    def test_attributes_and_module_assembly(self):
        for before, after in (('int f(void){return 1;}', '__attribute__((noinline)) int f(void){return 1;}'),
                              ('asm(".set K, 1"); int f(void){return 0;}', 'asm(".set K, 2"); int f(void){return 0;}')):
            with self.subTest(after=after):
                (self.before / 'case.c').write_text(before)
                (self.after / 'case.c').write_text(after)
                self.assertEqual(self.run_rv().returncode, 1)

    def test_reason(self):
        _, payload = self.case('int f(int x){return x+1;}', 'int f(int x){return x+2;}',
                               1, self.summary(changed=1))
        self.assertEqual(payload['functions'][0]['reason'], 'only constants differ')

    def test_revision_uses_work_tree_compile_database(self):
        repo = self.root / 'repo'
        for name in ('src', 'include', 'system', 'build'):
            (repo / name).mkdir(parents=True, exist_ok=True)
        env = dict(os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_SYSTEM=os.devnull,
                   GIT_AUTHOR_NAME='t', GIT_AUTHOR_EMAIL='t@t',
                   GIT_COMMITTER_NAME='t', GIT_COMMITTER_EMAIL='t@t')
        repo = repo.resolve()
        (repo / 'include' / 'v.h').write_text('#define V 1')
        (repo / 'system' / 's.h').write_text('#define S 1')
        (repo / 'src' / 'a.c').write_text('#include <v.h>\n#include <s.h>\nint f(void) { return V + S + K; }')
        (repo / '.gitignore').write_text('build/\n')
        for command in (['init', '-q'], ['add', '.'], ['commit', '-qm', '1']):
            subprocess.run(['git', *command], cwd=repo, check=True, env=env)
        (repo / 'build' / 'compile_commands.json').write_text(json.dumps([
            {'directory': str(repo / 'build'), 'file': str(repo / 'src' / 'a.c'),
             'arguments': ['clang', f'-I{repo}/include', '-isystem', f'{repo}/system', '-DK=1',
                           '-c', str(repo / 'src' / 'a.c')]}]))

        def compare():
            return subprocess.run([str(RV), '--before', 'HEAD', '--after', '.'],
                                  cwd=repo, env=env, text=True, capture_output=True)

        same = compare()
        self.assertEqual(same.returncode, 0, same.stderr)
        (repo / 'include' / 'v.h').write_text('#define V 2')
        changed = compare()
        self.assertEqual(changed.returncode, 1, changed.stderr + changed.stdout)


if __name__ == '__main__':
    unittest.main()
