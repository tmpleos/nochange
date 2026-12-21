#include "nochange.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unistd.h>
using namespace std;

// Trees are keyed by "name\x1fsource". Show the source only when a name is
// defined by several files in either tree, so file order cannot mispair them.
static void nameFunctions(Functions &before, Functions &after,
                          map<string, Location> &beforeFiles,
                          map<string, Location> &afterFiles) {
  set<string> repeated;
  for (const Functions *tree : {&before, &after}) {
    set<string> seen;
    for (const auto &[key, _] : *tree) {
      string name = key.substr(0, key.find('\x1f'));
      if (!seen.insert(name).second)
        repeated.insert(name);
    }
  }
  auto rename = [&](auto &entries) {
    remove_reference_t<decltype(entries)> renamed;
    for (auto &[key, value] : entries) {
      size_t split = key.find('\x1f');
      string name = key.substr(0, split);
      if (repeated.count(name))
        name += " [" + key.substr(split + 1) + "]";
      renamed[name] = std::move(value);
    }
    entries = std::move(renamed);
  };
  rename(before);
  rename(after);
  rename(beforeFiles);
  rename(afterFiles);
}

// The code of a header without comments and layout.
static string bare(const string &s) {
  string out;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (s.compare(i, 2, "//") == 0) {
      while (i + 1 < s.size() && s[i + 1] != '\n') ++i;
    } else if (s.compare(i, 2, "/*") == 0) {
      size_t end = s.find("*/", i + 2);
      i = end == string::npos ? s.size() : end + 1;
      if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
    } else if (c == '"' || (c == '\'' && (i == 0 || !isalnum((unsigned char)s[i - 1])))) {
      size_t j = i + 1;
      while (j < s.size() && s[j] != c && s[j] != '\n') j += s[j] == '\\' ? 2 : 1;
      out += s.substr(i, min(j, s.size() - 1) - i + 1);
      i = j;
    } else if (c == '\n') {
      while (!out.empty() && out.back() == ' ') out.pop_back();
      if (!out.empty() && out.back() != '\n') out += '\n';
    } else if (isspace((unsigned char)c)) {
      if (!out.empty() && out.back() != ' ' && out.back() != '\n') out += ' ';
    } else
      out += c;
  }
  return out;
}
static map<string, string> headers(const fs::path &root) {
  map<string, string> out;
  for (auto it = fs::recursive_directory_iterator(
           root, fs::directory_options::skip_permission_denied);
       it != fs::recursive_directory_iterator(); ++it) {
    const string name = it->path().filename().string();
    if (it->is_directory() && (name == ".git" || name.rfind(".nochange-", 0) == 0)) {
      it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file() && isHeader(it->path())) {
      ifstream in(it->path(), ios::binary);
      out[fs::relative(it->path(), root).generic_string()] =
          bare(string(istreambuf_iterator<char>(in), {}));
    }
  }
  return out;
}
// Macros nothing expands and templates nothing instantiates compile to nothing.
static bool unchecked(const map<string, string> &before, const map<string, string> &after) {
  auto defines = [](const string &s) {
    set<string> out;
    istringstream in(s);
    for (string line; getline(in, line);)
      if (line.rfind("#define ", 0) == 0 || line.rfind("# define ", 0) == 0)
        out.insert(line);
    return out;
  };
  for (const auto &[file, text] : after) {
    auto old = before.find(file);
    if (old == before.end() || old->second == text)
      continue;
    if (defines(old->second) != defines(text) || text.find("template") != string::npos)
      return true;
  }
  return false;
}
// A function in a header matters here only if both trees have it and no source
// file already reports it.
static void addHeaderFunctions(Functions &before, Functions &after,
                               Functions &headerBefore, Functions &headerAfter,
                               map<string, Location> &beforeFiles,
                               map<string, Location> &afterFiles,
                               map<string, Location> &headerBeforeFiles,
                               map<string, Location> &headerAfterFiles) {
  set<string> compiled;
  for (const Functions *tree : {&before, &after})
    for (const auto &[key, _] : *tree)
      compiled.insert(key.substr(0, key.find('\x1f')));
  for (const auto &[key, text] : headerBefore) {
    if (compiled.count(key.substr(0, key.find('\x1f'))) || !headerAfter.count(key))
      continue;
    before[key] = text;
    after[key] = headerAfter.at(key);
    beforeFiles[key] = headerBeforeFiles.at(key);
    afterFiles[key] = headerAfterFiles.at(key);
  }
}

struct Temp {
  fs::path path;
  explicit Temp(const string &rev) {
    char pattern[] = ".nochange-XXXXXX";
    char *created = mkdtemp(pattern);
    if (!created)
      throw runtime_error("cannot create temporary directory");
    path = created;
    try {
      fs::path archive = path / "archive.tar";
      fs::path projectRoot = trim(run("git rev-parse --show-toplevel"));
      fs::path absoluteArchive = fs::absolute(archive);
      run("git -C " + quote(projectRoot.string()) + " archive -o " +
          quote(absoluteArchive.string()) + " " + quote(rev));
      run("tar -xf " + quote(archive.string()) + " -C " + quote(path.string()));
      fs::remove(archive);
    } catch (...) {
      fs::remove_all(path);
      throw;
    }
  }
  ~Temp() {
    if (!path.empty())
      fs::remove_all(path);
  }
};

int main(int argc, char **argv) {
  try {
    Options options = parseArgs(argc, argv);
    if (options.help) {
      cout << usage() << '\n';
      return 0;
    }
    string beforeLabel = options.before, afterLabel = options.after;
    optional<Temp> beforeTemp, afterTemp;
    if (!fs::is_directory(options.before) || !fs::is_directory(options.after)) {
      try {
        options.repo = trim(run("git rev-parse --show-toplevel"));
      } catch (const exception &) {
        // Not in a repository; resolving the revision below reports the error.
      }
    }
    if (!fs::is_directory(options.before)) {
      beforeTemp.emplace(options.before);
      options.before = beforeTemp->path.string();
    }
    if (!fs::is_directory(options.after)) {
      afterTemp.emplace(options.after);
      options.after = afterTemp->path.string();
    }
    int beforeSkipped = 0, afterSkipped = 0;
    int beforeHidden = 0, afterHidden = 0;
    map<string, Location> beforeFiles, afterFiles;
    vector<string> skippedFiles;
    const auto headersBefore = headers(options.before), headersAfter = headers(options.after);
    for (const auto &[file, text] : headersBefore)
      if (headersAfter.count(file) && headersAfter.at(file) != text)
        options.changedHeaders.insert(file);
    Functions headerBefore, headerAfter;
    map<string, Location> headerBeforeFiles, headerAfterFiles;
    Functions before = compileTree(options.before, options, "before", beforeSkipped, beforeHidden, beforeFiles, skippedFiles, headerBefore, headerBeforeFiles);
    Functions after = compileTree(options.after, options, "after", afterSkipped, afterHidden, afterFiles, skippedFiles, headerAfter, headerAfterFiles);
    addHeaderFunctions(before, after, headerBefore, headerAfter, beforeFiles, afterFiles, headerBeforeFiles, headerAfterFiles);
    if (before.empty() && after.empty() && !beforeSkipped && !afterSkipped)
      throw runtime_error("nothing to compare: no compiled functions or data found");
    if (unchecked(headersBefore, headersAfter))
      cerr << "nochange: warning: macros or templates in headers changed. "
              "Unused ones are not checked.\n";
    nameFunctions(before, after, beforeFiles, afterFiles);
    Result result = compare(before, after, options.ignore);
    result.skipped = beforeSkipped + afterSkipped;
    result.hiddenSystem = beforeHidden + afterHidden;
    result.skippedFiles = std::move(skippedFiles);
    options.before = beforeLabel;
    options.after = afterLabel;
    output(result, before, after, beforeFiles, afterFiles, options);
    return result.changed ? 1 : 0;
  } catch (const exception &error) {
    cerr << "nochange: " << error.what() << '\n';
    return 2;
  }
}
