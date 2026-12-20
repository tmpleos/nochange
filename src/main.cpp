#include "nochange.h"
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <unistd.h>
using namespace std;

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
    map<string, string> beforeFiles, afterFiles;
    vector<string> skippedFiles;
    Functions before = compileTree(options.before, options, "before", beforeSkipped, beforeHidden, beforeFiles, skippedFiles);
    Functions after = compileTree(options.after, options, "after", afterSkipped, afterHidden, afterFiles, skippedFiles);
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
