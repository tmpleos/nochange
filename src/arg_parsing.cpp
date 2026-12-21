#include "nochange.h"
#include <stdexcept>
#include <thread>
#include <limits>
using namespace std;
string usage() {
  return "usage: nochange --before <dir|git-rev> --after <dir|git-rev> [--json | --markdown | --sarif] "
         "[--diff | --summary-only] [--keep-going] [--jobs N] [--include-system] [--include <glob>] [--exclude <glob>] "
         "[--opt-level 0..3] [--ignore <regex>] [-- compile flags]\n"
         "       nochange --help\n"
         "Globs match paths relative to each tree root; * and ? match within a "
         "directory, ** matches across directories.\n"
         "Repeat --include and --exclude as needed; excludes take precedence.";
}
Options parseArgs(int argc, char **argv) {
  Options options;
  options.jobs = max(1u, thread::hardware_concurrency());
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
    else if (arg == "--markdown")
      options.markdown = true;
    else if (arg == "--sarif")
      options.sarif = true;
    else if (arg == "--summary-only")
      options.summaryOnly = true;
    else if (arg == "--diff")
      options.showDiff = true;
    else if (arg == "--include-system")
      options.includeSystem = true;
    else if (arg == "--jobs") {
      string n = value();
      if (n.empty() || n.find_first_not_of("0123456789") != string::npos)
        throw runtime_error("jobs must be a positive integer");
      try {
        unsigned long parsed = stoul(n);
        if (parsed == 0 || parsed > numeric_limits<unsigned>::max())
          throw runtime_error("jobs must be a positive integer");
        options.jobs = static_cast<unsigned>(parsed);
      } catch (const out_of_range &) {
        throw runtime_error("jobs must be a positive integer");
      }
    }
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
  if (options.json + options.markdown + options.sarif > 1)
    throw runtime_error("use only one of --json, --markdown, --sarif");
  if (options.showDiff && options.summaryOnly)
    throw runtime_error("--diff and --summary-only cannot be combined");
  if (options.sarif && options.summaryOnly)
    throw runtime_error("--sarif and --summary-only cannot be combined");
  if (!options.help && (options.before.empty() || options.after.empty()))
    throw runtime_error(usage());
  return options;
}
