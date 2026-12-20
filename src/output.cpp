#include "nochange.h"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <regex>
#include <sstream>
#include <unistd.h>
using namespace std;

static string jsonEscape(const string &s) {
  string o;
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if (c == '\n') o += "\\n";
    else if (c == '\r') o += "\\r";
    else if (c == '\t') o += "\\t";
    else if (c < 0x20) {
      const char *hex = "0123456789abcdef";
      o += "\\u00"; o += hex[c >> 4]; o += hex[c & 15];
    } else o += c;
  }
  return o;
}
static vector<string> lines(const string &ir) {
  vector<string> v; istringstream in(ir); string line;
  while (getline(in, line)) v.push_back(line);
  return v;
}
static int instructions(const string &ir) {
  int count = 0;
  static const regex label(R"(^[-%A-Za-z$._0-9]+:)");
  for (const auto &line : lines(ir))
    if (!line.empty() && line != "}" && !regex_search(line, label) && line.rfind("define ", 0) != 0)
      ++count;
  return count;
}
static void fullDiff(const string &name, const string &before, const string &after) {
  cout << "--- before/" << name << "\n+++ after/" << name << "\n";
  for (const auto &line : lines(before)) cout << '-' << line << '\n';
  for (const auto &line : lines(after)) cout << '+' << line << '\n';
}
static void shortDiff(const string &before, const string &after, bool color) {
  auto a = lines(before), b = lines(after);
  size_t n = a.size(), m = b.size();
  vector<vector<int>> lcs(n + 1, vector<int>(m + 1));
  for (size_t i = n; i-- > 0;)
    for (size_t j = m; j-- > 0;)
      lcs[i][j] = a[i] == b[j] ? 1 + lcs[i + 1][j + 1] : max(lcs[i + 1][j], lcs[i][j + 1]);
  struct Line { char mark; string value; };
  vector<Line> changes;
  size_t i = 0, j = 0;
  while (i < n || j < m) {
    if (i < n && j < m && a[i] == b[j]) { changes.push_back({' ', a[i]}); ++i; ++j; }
    else if (i < n && (j == m || lcs[i + 1][j] >= lcs[i][j + 1])) changes.push_back({'-', a[i++]});
    else changes.push_back({'+', b[j++]});
  }
  vector<bool> visible(changes.size());
  for (size_t k = 0; k < changes.size(); ++k) if (changes[k].mark != ' ') {
    size_t lo = k > 2 ? k - 2 : 0, hi = min(changes.size(), k + 3);
    for (size_t t = lo; t < hi; ++t) visible[t] = true;
  }
  bool gap = false;
  for (size_t k = 0; k < changes.size(); ++k) {
    if (!visible[k]) { gap = true; continue; }
    if (gap) { cout << "  ...\n"; gap = false; }
    const auto &line = changes[k];
    if (color && line.mark != ' ') cout << (line.mark == '+' ? "\033[32m" : "\033[31m");
    cout << "  " << line.mark << line.value;
    if (color && line.mark != ' ') cout << "\033[0m";
    cout << '\n';
  }
}
void output(const Result &result, const Functions &before, const Functions &after,
            const map<string, string> &beforeFiles, const map<string, string> &afterFiles,
            const Options &options) {
  const auto &status = result.status;
  auto count = [&](const string &key) { auto it = result.counts.find(key); return it == result.counts.end() ? 0 : it->second; };
  auto file = [&](const string &name) -> string {
    auto a = afterFiles.find(name), b = beforeFiles.find(name);
    return a != afterFiles.end() ? a->second : b != beforeFiles.end() ? b->second : "";
  };
  if (options.json) {
    cout << "{\"summary\":{";
    bool first = true;
    for (const char *key : {"identical-after-compile", "changed", "added", "removed"}) {
      if (!first) cout << ',';
      first = false;
      cout << '"' << key << "\":" << count(key);
    }
    cout << ",\"skipped\":" << result.skipped << ",\"hidden_system\":" << result.hiddenSystem << "},\"functions\":[";
    first = true;
    for (const auto &[name, state] : status) {
      if (!first) cout << ',';
      first = false;
      cout << "{\"name\":\"" << jsonEscape(name) << "\",\"status\":\"" << state
           << "\",\"file\":\"" << jsonEscape(file(name)) << "\",\"instructions_before\":"
           << (before.count(name) ? instructions(before.at(name)) : 0)
           << ",\"instructions_after\":" << (after.count(name) ? instructions(after.at(name)) : 0) << '}';
    }
    cout << "]}" << endl; return;
  }
  bool color = isatty(STDOUT_FILENO) && getenv("NO_COLOR") == nullptr;
  cout << "Comparing " << options.before << " -> " << options.after << " (-O" << options.opt << ")\n";
  for (const char *section : {"changed", "added", "removed"}) {
    cout << "\n" << section << " (" << count(section) << "):\n";
    for (const auto &[name, state] : status) if (state == section) {
      cout << "  " << name << " — " << file(name) << " (instructions "
           << (before.count(name) ? instructions(before.at(name)) : 0) << " -> "
           << (after.count(name) ? instructions(after.at(name)) : 0) << ")\n";
      if (state == "changed") {
        if (options.showDiff) fullDiff(name, before.at(name), after.at(name));
        else shortDiff(before.at(name), after.at(name), color);
      }
    }
  }
  cout << "\nidentical after compilation: " << count("identical-after-compile") << '\n';
  for (const auto &path : result.skippedFiles) cout << "skipped: " << path << " (compilation failed)\n";
  cout << "system-header functions hidden: " << result.hiddenSystem << '\n';
  cout << "Summary: " << status.size() << " functions; " << count("changed") << " changed, "
       << count("added") << " added, " << count("removed") << " removed, "
       << count("identical-after-compile") << " identical; " << result.skipped
       << " skipped files; " << result.hiddenSystem << " hidden system-header functions\n";
}
