#include "nochange.h"
#include <algorithm>
#include <cstdlib>
#include <cxxabi.h>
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
// C++ symbols are printed demangled; a " [file]" suffix is kept as is.
static string display(const string &key) {
  size_t split = key.find(" [");
  string name = key.substr(0, split);
  if (name.size() > 1 && name.front() == '"' && name.back() == '"')
    name = name.substr(1, name.size() - 2);
  int status = 0;
  char *plain = name.rfind("_Z", 0) == 0
                    ? abi::__cxa_demangle(name.c_str(), nullptr, nullptr, &status)
                    : nullptr;
  if (plain) {
    name = plain;
    free(plain);
  }
  // Spell out the standard string the way it is written in source.
  static const regex inlineNamespace("std::__(cxx11|1)::"), abiTag("\\[abi:[^\\]]*\\]"),
      stdString("std::basic_string<char, std::char_traits<char>, std::allocator<char> ?>");
  name = regex_replace(name, inlineNamespace, "std::");
  name = regex_replace(name, abiTag, "");
  name = regex_replace(name, stdString, "std::string");
  return split == string::npos ? name : name + key.substr(split);
}
static string markdownCode(const string &s) {
  string o;
  for (char c : s) o += c == '|' ? string("\\|") : string(1, c == '`' ? '\'' : c);
  return "`" + o + "`";
}
static string uri(const string &path) {
  string o;
  const char *hex = "0123456789ABCDEF";
  for (unsigned char c : path)
    if (isalnum(c) || string("-._~/").find(c) != string::npos) o += c;
    else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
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
    if (!line.empty() && line != "}" && line[0] != '@' && line.rfind("attributes ", 0) != 0 &&
        line.rfind("module asm ", 0) != 0 && !regex_search(line, label) && line.rfind("define ", 0) != 0)
      ++count;
  return count;
}
// A short hint at what kind of difference this is, to help triage.
static string reason(const string &before, const string &after) {
  auto part = [](const string &ir, bool data) {
    vector<string> v;
    for (const auto &line : lines(ir))
      if (!line.empty() && (line[0] == '@') == data) v.push_back(line);
    return v;
  };
  auto a = part(before, false), b = part(after, false);
  if (a == b) return "data differs";
  auto code = [](vector<string> v) {
    v.erase(remove_if(v.begin(), v.end(), [](const string &l) { return l.rfind("attributes ", 0) == 0; }), v.end());
    return v;
  };
  if (code(a) == code(b)) return "attributes differ";
  // Literals are written inline as {definition}.
  auto stripData = [](vector<string> v) {
    for (auto &line : v) {
      size_t from = line.find("{private "), to = line.rfind('}');
      if (from == string::npos) from = line.find("{internal ");
      if (from != string::npos && to != string::npos && to > from) line.erase(from, to - from + 1);
    }
    return v;
  };
  if (stripData(a) == stripData(b)) return "data differs";
  auto calls = [](const vector<string> &v) {
    static const regex call(R"re(\b(call|invoke)\b[^@%]*([@%]("[^"]+"|[-A-Za-z$._0-9]+))\()re");
    vector<string> names;
    smatch m;
    for (const auto &line : v)
      if (regex_search(line, m, call) && m[2].str().rfind("@llvm.", 0) != 0)
        names.push_back(m[2].str()[0] == '@' ? m[2].str() : "indirect");
    sort(names.begin(), names.end());
    return names;
  };
  if (calls(a) != calls(b)) return "calls differ";
  auto sorted = [](vector<string> v) { sort(v.begin(), v.end()); return v; };
  if (sorted(a) == sorted(b)) return "same lines in a different order";
  auto blank = [](vector<string> v) {
    // Numbers after a space or bracket are literals; %N and i32 are not.
    static const regex number(R"(([ (\[<])-?[0-9]+(\.[0-9]+(e[+-]?[0-9]+)?)?\b)");
    for (auto &line : v) line = regex_replace(line, number, "$1N");
    return v;
  };
  if (blank(a) == blank(b)) return "only constants differ";
  return "instructions differ";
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
            const map<string, Location> &beforeFiles, const map<string, Location> &afterFiles,
            const Options &options) {
  const auto &status = result.status;
  auto count = [&](const string &key) { auto it = result.counts.find(key); return it == result.counts.end() ? 0 : it->second; };
  auto location = [&](const string &name) -> Location {
    auto a = afterFiles.find(name), b = beforeFiles.find(name);
    return a != afterFiles.end() ? a->second : b != beforeFiles.end() ? b->second : Location{};
  };
  auto file = [&](const string &name) { return location(name).file; };
  if (options.sarif) {
    cout << "{\"version\":\"2.1.0\",\"$schema\":\"https://json.schemastore.org/sarif-2.1.0.json\","
         << "\"runs\":[{\"tool\":{\"driver\":{\"name\":\"nochange\",\"rules\":["
         << "{\"id\":\"changed\"},{\"id\":\"added\"},{\"id\":\"removed\"}]}},";
    if (result.skipped)
      cout << "\"invocations\":[{\"executionSuccessful\":true,\"toolExecutionNotifications\":[{\"level\":\"warning\",\"message\":{\"text\":\""
           << result.skipped << " files skipped; comparison is incomplete\"}}]}],";
    cout << "\"results\":[";
    bool first = true;
    for (const auto &[name, state] : status) {
      if (state == "identical-after-compile") continue;
      if (!first) cout << ',';
      first = false;
      cout << "{\"ruleId\":\"" << state << "\",\"level\":\"warning\",\"message\":{\"text\":\""
           << jsonEscape(display(name)) << ": compiled code " << state
           << (state == "changed" ? " (" + reason(before.at(name), after.at(name)) + ")" : "")
           << "\"},\"locations\":[{\"physicalLocation\":{\"artifactLocation\":{\"uri\":\""
           << uri(file(name)) << "\"}";
      if (location(name).line > 0)
        cout << ",\"region\":{\"startLine\":" << location(name).line << '}';
      cout << "}}]}";
    }
    cout << "]}]}" << endl; return;
  }
  auto totals = [&] {
    return to_string(status.size()) + " functions; " + to_string(count("changed")) + " changed, " +
           to_string(count("added")) + " added, " + to_string(count("removed")) + " removed, " +
           to_string(count("identical-after-compile")) + " identical; " + to_string(result.skipped) +
           " skipped files; " + to_string(result.hiddenSystem) + " hidden system-header functions";
  };
  if (options.markdown) {
    cout << "## nochange: " << markdownCode(options.before) << " → " << markdownCode(options.after)
         << " (-O" << options.opt << ")\n\n" << totals() << "\n";
    for (const auto &path : result.skippedFiles)
      cout << "\n- skipped: " << markdownCode(path) << " (compilation failed)";
    if (!result.skippedFiles.empty()) cout << '\n';
    if (options.summaryOnly) return;
    if (result.changed) {
      cout << "\n| Status | Function | File | Instructions | Why |\n|---|---|---|---|---|\n";
      for (const char *section : {"changed", "added", "removed"})
        for (const auto &[name, state] : status) if (state == section)
          cout << "| " << state << " | " << markdownCode(display(name)) << " | " << markdownCode(file(name))
               << " | " << (before.count(name) ? instructions(before.at(name)) : 0) << " → "
               << (after.count(name) ? instructions(after.at(name)) : 0) << " | "
               << (state == "changed" ? reason(before.at(name), after.at(name)) : "") << " |\n";
    }
    if (options.showDiff)
      for (const auto &[name, state] : status) if (state == "changed") {
        cout << "\n~~~~diff\n";
        fullDiff(display(name), before.at(name), after.at(name));
        cout << "~~~~\n";
      }
    return;
  }
  if (options.json) {
    cout << "{\"summary\":{";
    bool first = true;
    for (const char *key : {"identical-after-compile", "changed", "added", "removed"}) {
      if (!first) cout << ',';
      first = false;
      cout << '"' << key << "\":" << count(key);
    }
    cout << ",\"skipped\":" << result.skipped << ",\"hidden_system\":" << result.hiddenSystem << '}';
    if (options.summaryOnly) { cout << '}' << endl; return; }
    cout << ",\"functions\":[";
    first = true;
    for (const auto &[name, state] : status) {
      if (!first) cout << ',';
      first = false;
      cout << "{\"name\":\"" << jsonEscape(name) << "\",\"status\":\"" << state
           << "\",\"file\":\"" << jsonEscape(file(name)) << "\",\"instructions_before\":"
           << (before.count(name) ? instructions(before.at(name)) : 0)
           << ",\"instructions_after\":" << (after.count(name) ? instructions(after.at(name)) : 0);
      if (state == "changed") cout << ",\"reason\":\"" << reason(before.at(name), after.at(name)) << '"';
      cout << '}';
    }
    cout << "]}" << endl; return;
  }
  bool color = isatty(STDOUT_FILENO) && getenv("NO_COLOR") == nullptr;
  cout << "Comparing " << options.before << " -> " << options.after << " (-O" << options.opt << ")\n";
  if (options.summaryOnly) {
    for (const auto &path : result.skippedFiles) cout << "skipped: " << path << " (compilation failed)\n";
    cout << "Summary: " << totals() << '\n';
    return;
  }
  for (const char *section : {"changed", "added", "removed"}) {
    cout << "\n" << section << " (" << count(section) << "):\n";
    for (const auto &[name, state] : status) if (state == section) {
      cout << "  " << display(name) << " — " << file(name) << " (instructions "
           << (before.count(name) ? instructions(before.at(name)) : 0) << " -> "
           << (after.count(name) ? instructions(after.at(name)) : 0) << ")"
           << (state == "changed" ? ": " + reason(before.at(name), after.at(name)) : "") << "\n";
      if (state == "changed") {
        if (options.showDiff) fullDiff(display(name), before.at(name), after.at(name));
        else shortDiff(before.at(name), after.at(name), color);
      }
    }
  }
  cout << "\nidentical after compilation: " << count("identical-after-compile") << '\n';
  for (const auto &path : result.skippedFiles) cout << "skipped: " << path << " (compilation failed)\n";
  cout << "system-header functions hidden: " << result.hiddenSystem << '\n';
  cout << "Summary: " << totals() << '\n';
}
