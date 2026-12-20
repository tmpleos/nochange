#include "nochange.h"
#include <iostream>
#include <sstream>
using namespace std;

static string jsonEscape(const string &s) {
  string o;
  for (char c : s) {
    if (c == '"' || c == '\\') {
      o += '\\';
      o += c;
    } else if (c == '\n')
      o += "\\n";
    else if (c == '\r')
      o += "\\r";
    else if (c == '\t')
      o += "\\t";
    else
      o += c;
  }
  return o;
}
static void diff(const string &name, const string &before,
                 const string &after) {
  cout << "--- before/" << name << "\n+++ after/" << name << "\n";
  istringstream a(before), b(after);
  string x;
  while (getline(a, x))
    cout << "-" << x << "\n";
  while (getline(b, x))
    cout << "+" << x << "\n";
}
void output(const Result &result, const Functions &before,
            const Functions &after, bool json, bool showDiff) {
  const auto &status = result.status;
  const auto &counts = result.counts;
  auto count = [&](const string &key) {
    auto it = counts.find(key);
    return it == counts.end() ? 0 : it->second;
  };
  if (json) {
    cout << "{\"summary\":{";
    bool first = true;
    for (const char *key :
         {"identical-after-compile", "changed", "added", "removed"}) {
      if (!first)
        cout << ',';
      first = false;
      cout << '"' << key << "\":" << count(key);
    }
    cout << ",\"skipped\":" << result.skipped
         << ",\"hidden_system\":" << result.hiddenSystem;
    cout << "},\"functions\":[";
    first = true;
    for (const auto &[name, state] : status) {
      if (!first)
        cout << ',';
      first = false;
      cout << "{\"name\":\"" << jsonEscape(name) << "\",\"status\":\"" << state
           << "\"}";
    }
    cout << "]}" << endl;
    return;
  }
  cout << status.size() << " functions: " << count("identical-after-compile")
       << " identical after compilation, " << count("changed") << " changed, "
       << count("added") << " added, " << count("removed") << " removed, "
       << result.skipped << " skipped files, " << result.hiddenSystem
       << " system-header functions hidden\n";
  if (result.skipped)
    cout << "WARNING: " << result.skipped
         << " files failed to compile and were skipped across the two trees; "
            "results are incomplete.\n";
  for (const auto &[name, state] : status)
    if (state != "identical-after-compile")
      cout << state << ": " << name << '\n';
  if (showDiff)
    for (const auto &[name, state] : status)
      if (state == "changed")
        diff(name, before.at(name), after.at(name));
}
