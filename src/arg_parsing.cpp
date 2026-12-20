#include "nochange.h"
#include <stdexcept>
using namespace std;
string usage() {
  return "usage: nochange --before <dir|git-rev> --after <dir|git-rev> [--json] "
         "[--diff] [--keep-going] [--include <glob>] [--exclude <glob>] "
         "[--opt-level 0..3] [--ignore <regex>] [-- compile flags]\n"
         "       nochange --help\n"
         "Globs match paths relative to each tree root; * and ? match within a "
         "directory, ** matches across directories.\n"
         "Repeat --include and --exclude as needed; excludes take precedence.";
}
Options parseArgs(int argc, char **argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    string arg = argv[i];
    auto value = [&]() {
      if (i + 1 >= argc)
        throw runtime_error("missing value for " + arg);
      return string(argv[++i]);
    };
    if (arg == "--before")
      options.before = value();
    else if (arg == "--after")
      options.after = value();
    else if (arg == "--json")
      options.json = true;
    else if (arg == "--diff")
      options.showDiff = true;
    else if (arg == "--keep-going")
      options.keepGoing = true;
    else if (arg == "--include")
      options.include.push_back(value());
    else if (arg == "--exclude")
      options.exclude.push_back(value());
    else if (arg == "--help" || arg == "-h")
      options.help = true;
    else if (arg == "--ignore")
      options.ignore = value();
    else if (arg == "--opt-level") {
      string level = value();
      if (level.size() != 1 || level[0] < '0' || level[0] > '3')
        throw runtime_error("opt level must be 0..3");
      options.opt = level[0] - '0';
    } else if (arg == "--") {
      while (++i < argc)
        options.extra.emplace_back(argv[i]);
      break;
    } else
      throw runtime_error("unknown argument: " + arg);
  }
  if (!options.help && (options.before.empty() || options.after.empty()))
    throw runtime_error(usage());
  return options;
}
