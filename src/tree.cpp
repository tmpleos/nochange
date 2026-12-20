#include "nochange.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>
using namespace std;

string quote(const string &s) {
  string q = "'";
  for (char c : s)
    q += c == '\'' ? "'\\''" : string(1, c);
  return q + "'";
}
string run(const string &cmd) {
  FILE *p = popen((cmd + " 2>&1").c_str(), "r");
  if (!p)
    throw runtime_error("cannot start command");
  string out;
  array<char, 4096> buf{};
  while (fgets(buf.data(), buf.size(), p))
    out += buf.data();
  int status = pclose(p);
  if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status))
    throw runtime_error(cmd + "\n" + out);
  return out;
}
static bool source(const fs::path &p) {
  return p.extension() == ".c" || p.extension() == ".cc" ||
         p.extension() == ".cpp" || p.extension() == ".cxx";
}
static regex globRegex(const string &glob) {
  string pattern = "^";
  for (size_t i = 0; i < glob.size(); ++i) {
    char c = glob[i];
    if (c == '*') {
      if (i + 1 < glob.size() && glob[i + 1] == '*') {
        ++i;
        if (i + 1 < glob.size() && glob[i + 1] == '/') {
          ++i;
          pattern += "(?:.*/)?";
        } else
          pattern += ".*";
      } else
        pattern += "[^/]*";
    } else if (c == '?')
      pattern += "[^/]";
    else {
      if (string(".()+^$|{}[]\\").find(c) != string::npos)
        pattern += '\\';
      pattern += c;
    }
  }
  return regex(pattern + "$", regex::ECMAScript);
}
static vector<regex> patterns(const vector<string> &globs) {
  vector<regex> result;
  for (const auto &glob : globs)
    result.push_back(globRegex(glob));
  return result;
}
static bool matches(const string &path, const vector<regex> &patterns) {
  for (const auto &pattern : patterns)
    if (regex_match(path, pattern))
      return true;
  return false;
}
static vector<fs::path> sources(const fs::path &root, const Options &options) {
  vector<fs::path> v;
  auto included = patterns(options.include);
  auto excluded = patterns(options.exclude);
  for (auto it = fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied);
       it != fs::recursive_directory_iterator(); ++it) {
    if (it->is_directory() &&
        (it->path().filename() == ".git" ||
         it->path().filename().string().rfind(".nochange-", 0) == 0)) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file() && source(it->path())) {
      string relative = fs::relative(it->path(), root).generic_string();
      if ((included.empty() || matches(relative, included)) &&
          !matches(relative, excluded))
        v.push_back(it->path());
    }
  }
  sort(v.begin(), v.end());
  return v;
}
map<string, string> compileTree(const fs::path &root, const Options &options,
                                const string &side, int &skipped) {
  map<string, string> all;
  auto db = database(root);
  auto files = sources(root, options);
  for (auto &f : files) {
    const Entry *e = nullptr;
    for (auto &x : db)
      if (fs::weakly_canonical(x.file) == fs::weakly_canonical(f)) {
        e = &x;
        break;
      }
    string compiler = f.extension() == ".c" ? "clang" : "clang++";
    string cmd = compiler + " -O" + to_string(options.opt) + " -S -emit-llvm -g0 -o - ";
    for (auto &x : flags(e, f, root))
      cmd += quote(x) + " ";
    for (auto &x : options.extra)
      cmd += quote(x) + " ";
    cmd += quote(f.string());
    string ir;
    try {
      ir = run(cmd);
    } catch (const runtime_error &error) {
      if (!options.keepGoing)
        throw;
      ++skipped;
      cerr << "nochange: warning: skipped " << side << "/"
           << fs::relative(f, root).generic_string()
           << " (compilation failed): " << error.what() << '\n';
      continue;
    }
    auto funcs = functions(ir);
    for (auto &[n, ir] : funcs) {
      string key = n;
      if (all.count(key))
        key = n + " [" + fs::relative(f, root).string() + "]";
      all[key] = ir;
    }
  }
  return all;
}
