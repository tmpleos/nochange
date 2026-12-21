#include "nochange.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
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

// Headers are only compiled through the sources that use them.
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
    const auto ext = it->path().extension();
    if (it->is_regular_file() && (ext == ".h" || ext == ".hh" || ext == ".hpp" || ext == ".hxx")) {
      ifstream in(it->path(), ios::binary);
      out[fs::relative(it->path(), root).generic_string()] =
          string(istreambuf_iterator<char>(in), {});
    }
  }
  return out;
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
    Functions before = compileTree(options.before, options, "before", beforeSkipped, beforeHidden, beforeFiles, skippedFiles);
    Functions after = compileTree(options.after, options, "after", afterSkipped, afterHidden, afterFiles, skippedFiles);
    const bool headersChanged = headers(options.before) != headers(options.after);
    if (before.empty() && after.empty() && !beforeSkipped && !afterSkipped)
      throw runtime_error("nothing to compare: no compiled functions or data found");
    if (headersChanged)
      cerr << "nochange: warning: headers differ. Inline functions, templates and "
              "macros that no compiled source uses are not checked.\n";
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
