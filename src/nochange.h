#pragma once
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace fs = std::filesystem;
struct Entry {
  fs::path file, directory;
  std::vector<std::string> args;
};
struct Location {
  std::string file;
  int line = 0;
};
struct Options {
  std::string before, after, ignore;
  fs::path repo; // work tree root, set when a side is a git revision
  bool json = false, showDiff = false, keepGoing = false, help = false;
  bool includeSystem = false;
  std::set<std::string> changedHeaders; // differ in more than comments and layout
  bool markdown = false, sarif = false, summaryOnly = false;
  unsigned jobs = 1;
  int opt = 2;
  std::vector<std::string> extra;
  std::vector<std::string> include, exclude;
};
using Functions = std::map<std::string, std::string>;
struct Result {
  std::map<std::string, std::string> status;
  std::map<std::string, int> counts;
  bool changed = false;
  int skipped = 0;
  int hiddenSystem = 0;
  std::vector<std::string> skippedFiles;
};
Options parseArgs(int argc, char **argv);
std::string usage();
std::string quote(const std::string &value);
std::string run(const std::string &command);
std::string trim(std::string value);
bool isHeader(const fs::path &path);
std::vector<Entry> database(const fs::path &root);
std::vector<std::string> flags(const Entry *entry, const fs::path &file,
                               const fs::path &root);
Functions functions(const std::string &ir);
std::map<std::string, std::pair<fs::path, int>> definingFiles(const std::string &ir);
Functions compileTree(const fs::path &root, const Options &options,
                      const std::string &side, int &skipped, int &hiddenSystem,
                      std::map<std::string, Location> &files,
                      std::vector<std::string> &skippedFiles,
                      Functions &headerFunctions,
                      std::map<std::string, Location> &headerFiles);
Result compare(const Functions &before, const Functions &after,
               const std::string &ignore);
void output(const Result &result, const Functions &before,
            const Functions &after, const std::map<std::string, Location> &beforeFiles,
            const std::map<std::string, Location> &afterFiles,
            const Options &options);
