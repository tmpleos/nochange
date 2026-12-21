#include "nochange.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <atomic>
#include <thread>
#include <exception>
#include <regex>
#include <sstream>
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
static vector<fs::path> systemPaths(const string &compiler) {
  string probe = run(compiler + " -E -x c++ - -v < /dev/null");
  vector<fs::path> paths;
  istringstream in(probe);
  string line;
  bool reading = false;
  while (getline(in, line)) {
    if (line.find("#include <...> search starts here:") != string::npos) {
      reading = true;
      continue;
    }
    if (line.find("End of search list.") != string::npos)
      reading = false;
    else if (reading) {
      line = trim(line);
      auto framework = line.find(" (framework directory)");
      if (framework != string::npos)
        line.resize(framework);
      if (!line.empty() && line[0] == '/')
        paths.push_back(fs::weakly_canonical(line));
    }
  }
  return paths;
}
static bool under(const fs::path &path, const fs::path &root) {
  auto p = path.begin(), r = root.begin();
  for (; r != root.end(); ++r, ++p)
    if (p == path.end() || *p != *r)
      return false;
  return true;
}
// Point a work tree path at the same path inside `tree`, if it exists there.
// Anything else (such as generated headers in a build directory) is left as is.
static string rebase(const string &value, const fs::path &repo,
                     const fs::path &tree) {
  const string from = repo.string();
  size_t at = from.empty() ? string::npos : value.find(from);
  if (at == string::npos)
    return value;
  string rest = value.substr(at + from.size());
  if (!rest.empty() && rest[0] != '/')
    return value;
  fs::path moved = (tree.string() + rest);
  moved = moved.lexically_normal();
  return fs::exists(moved) ? value.substr(0, at) + moved.string() : value;
}
bool isHeader(const fs::path &p) {
  return p.extension() == ".h" || p.extension() == ".hh" ||
         p.extension() == ".hpp" || p.extension() == ".hxx";
}
// Compile a header on its own, keeping the functions nothing uses: emit them
// unoptimized, make them externally visible, then optimize.
static string headerIR(const string &command, const string &compiler, int opt) {
  string ir = run(command);
  static const regex hidden("(^|\n)define (internal|private|available_externally) ");
  static const regex discardable("(^|\n)define linkonce_odr ");
  ir = regex_replace(ir, hidden, "$1define ");
  ir = regex_replace(ir, discardable, "$1define weak_odr ");
  char pattern[] = "/tmp/nochange-ir-XXXXXX";
  int fd = mkstemp(pattern);
  if (fd < 0)
    throw runtime_error("cannot create temporary file");
  close(fd);
  struct Remove {
    const char *path;
    ~Remove() { ::unlink(path); }
  } remove{pattern};
  ofstream(pattern) << ir;
  return run(compiler + " -O" + to_string(opt) +
             " -Wno-override-module -S -emit-llvm -o - -x ir " + quote(pattern));
}
struct Compiled {
  Functions funcs;
  map<string, pair<fs::path, int>> definitions;
  string error;
};
Functions compileTree(const fs::path &root, const Options &options,
                      const string &side, int &skipped, int &hiddenSystem,
                      map<string, Location> &functionFiles, vector<string> &skippedFiles,
                      Functions &headerFunctions, map<string, Location> &headerFiles) {
  Functions all;
  auto db = database(root);
  if (db.empty() && !options.repo.empty())
    db = database(options.repo);
  if (db.empty() && !options.repo.empty())
    db = database(options.repo / "build");
  const fs::path base = fs::absolute(root);
  auto files = sources(base, options);
  vector<Compiled> results(files.size());
  const fs::path project = fs::weakly_canonical(base);
  auto moved = [&](const string &value) {
    return rebase(value, options.repo, project);
  };
  vector<fs::path> cppSystem, cSystem;
  if (!options.includeSystem && !files.empty()) {
    cppSystem = systemPaths("clang++");
    cSystem = systemPaths("clang");
  }
  atomic<size_t> next{0};
  auto worker = [&] {
    size_t i;
    while ((i = next.fetch_add(1)) < files.size()) {
      const auto &f = files[i];
      const Entry *e = nullptr;
      for (const auto &x : db)
        if (fs::weakly_canonical(moved(x.file.string())) == fs::weakly_canonical(f)) {
          e = &x;
          break;
        }
      string compiler = f.extension() == ".c" ? "clang" : "clang++";
      string cmd = "cd " + quote((e ? moved(e->directory.string()) : base.string())) + " && " +
                   compiler + " -O" + to_string(options.opt) +
                   " -S -emit-llvm -o - ";
      for (const auto &x : flags(e, f, base))
        cmd += quote(moved(x)) + " ";
      for (const auto &x : options.extra)
        cmd += quote(x) + " ";
      cmd += "-gline-tables-only " + quote(f.string());
      try {
        string ir = run(cmd);
        results[i].funcs = functions(ir);
        results[i].definitions = definingFiles(ir);
      } catch (const exception &error) {
        results[i].error = error.what();
      }
    }
  };
  vector<thread> threads;
  unsigned workers = min<size_t>(options.jobs, files.size());
  for (unsigned i = 1; i < workers; ++i)
    threads.emplace_back(worker);
  worker();
  for (auto &thread : threads)
    thread.join();
  for (size_t i = 0; i < files.size(); ++i) {
    auto &result = results[i];
    const auto &f = files[i];
    if (!result.error.empty()) {
      if (!options.keepGoing)
        throw runtime_error(result.error);
      ++skipped;
      skippedFiles.push_back(side + "/" + fs::relative(f, base).generic_string());
      cerr << "nochange: warning: skipped " << side << "/"
           << fs::relative(f, base).generic_string()
           << " (compilation failed): " << result.error << '\n';
      continue;
    }
    for (auto &[n, ir] : result.funcs) {
      if (!options.includeSystem) {
        auto it = result.definitions.find(n);
        if (it != result.definitions.end() && !it->second.first.empty()) {
          fs::path definition = it->second.first;
          if (definition.is_relative())
            definition = f.parent_path() / definition;
          definition = fs::weakly_canonical(definition);
          const auto &system = f.extension() == ".c" ? cSystem : cppSystem;
          if (!under(definition, project) &&
              any_of(system.begin(), system.end(), [&](const fs::path &p) {
                return under(definition, p);
              })) {
            ++hiddenSystem;
            continue;
          }
        }
      }
      const string key = n + '\x1f' + fs::relative(f, base).generic_string();
      all[key] = ir;
      fs::path location = f;
      auto definition = result.definitions.find(n);
      int line = 0;
      if (definition != result.definitions.end() && !definition->second.first.empty()) {
        location = definition->second.first;
        line = definition->second.second;
        if (location.is_relative())
          location = f.parent_path() / location;
      }
      location = fs::weakly_canonical(location);
      if (under(location, project))
        functionFiles[key] = {location.lexically_relative(project).generic_string(), line};
      else
        functionFiles[key] = {fs::relative(f, base).generic_string(), 0};
    }
  }
  if (options.changedHeaders.empty())
    return all;
  vector<fs::path> headers;
  auto excluded = patterns(options.exclude);
  for (auto it = fs::recursive_directory_iterator(
           base, fs::directory_options::skip_permission_denied);
       it != fs::recursive_directory_iterator(); ++it) {
    const string name = it->path().filename().string();
    if (it->is_directory() && (name == ".git" || name.rfind(".nochange-", 0) == 0)) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file() && isHeader(it->path()) &&
        options.changedHeaders.count(fs::relative(it->path(), base).generic_string()) &&
        !matches(fs::relative(it->path(), base).generic_string(), excluded))
      headers.push_back(it->path());
  }
  sort(headers.begin(), headers.end());
  const Entry *e = db.empty() ? nullptr : &db.front();
  for (const auto &h : headers) {
    const string relative = fs::relative(h, base).generic_string();
    auto compile = [&](const string &compiler, const string &language) {
      string cmd = "cd " + quote((e ? moved(e->directory.string()) : base.string())) + " && " +
                   compiler + " -O" + to_string(options.opt) +
                   " -femit-all-decls -Xclang -disable-llvm-passes -S -emit-llvm -o - ";
      for (const auto &x : flags(e, h, base))
        cmd += quote(moved(x)) + " ";
      for (const auto &x : options.extra)
        cmd += quote(x) + " ";
      cmd += "-gline-tables-only -x " + language + " " + quote(h.string());
      return headerIR(cmd, compiler, options.opt);
    };
    string ir;
    try {
      if (h.extension() == ".h") {
        try {
          ir = compile("clang", "c");
        } catch (const exception &) {
          ir = compile("clang++", "c++");
        }
      } else
        ir = compile("clang++", "c++");
    } catch (const exception &) {
      cerr << "nochange: warning: " << side << "/" << relative
           << " does not compile on its own; unused code in it is not checked\n";
      continue;
    }
    auto definitions = definingFiles(ir);
    for (auto &[n, text] : functions(ir)) {
      auto definition = definitions.find(n);
      if (definition == definitions.end())
        continue;
      fs::path where = definition->second.first;
      if (where.is_relative())
        where = (e ? fs::path(moved(e->directory.string())) : base) / where;
      if (fs::weakly_canonical(where) != fs::weakly_canonical(h))
        continue;
      const string key = n + '\x1f' + relative;
      headerFunctions[key] = text;
      headerFiles[key] = {relative, definition->second.second};
    }
  }
  return all;
}
