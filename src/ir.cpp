#include "nochange.h"
#include <functional>
#include <regex>
#include <set>
#include <sstream>
using namespace std;
std::string trim(std::string value) {
  auto first = value.find_first_not_of(" \t\r\n");
  auto last = value.find_last_not_of(" \t\r\n");
  return first == std::string::npos ? ""
                                    : value.substr(first, last - first + 1);
}

static string replaceRegex(string s, const regex &r, const string &with) {
  return regex_replace(s, r, with);
}
static string normalize(const string &raw) {
  vector<string> lines;
  istringstream in(raw);
  string line;
  while (getline(in, line)) {
    line = trim(line);
    if (line.empty() || line[0] == ';')
      continue;
    line = replaceRegex(line, regex("[[:space:]]*,? !dbg ![0-9]+"), "");
    line = replaceRegex(
        line, regex("[[:space:]]*,? ![A-Za-z][A-Za-z0-9_.]* ![0-9]+"), "");
    line = replaceRegex(line, regex(" #[0-9]+(?=[[:space:]]|\\{)"), "");
    lines.push_back(line);
  }
  if (lines.empty())
    return "";
  lines[0] = replaceRegex(lines[0], regex("\\brange\\([^)]*\\)"), "");
  lines[0] =
      replaceRegex(lines[0], regex("@(?:\\\"[^\\\"]+\\\"|[-A-Za-z$._0-9]+)\\("),
                   "@FUNCTION(");
  map<string, string> ids;
  regex def("^%([-A-Za-z$._0-9]+)\\s*="), label("^([-A-Za-z$._0-9]+):"),
      tok("%([-A-Za-z$._0-9]+)");
  auto add = [&](string name) {
    if (!ids.count(name))
      ids[name] = to_string(ids.size());
  };
  // Argument names are the trailing percent tokens in each comma-separated
  // parameter.
  string h = lines[0];
  auto a = h.find('('), b = h.rfind(')');
  if (a != string::npos && b != string::npos && b > a) {
    string params = h.substr(a + 1, b - a - 1);
    istringstream ps(params);
    string p;
    while (getline(ps, p, ',')) {
      smatch m;
      if (regex_search(p, m, regex("%([-A-Za-z$._0-9]+)\\s*$")))
        add(m[1]);
    }
  }
  for (size_t i = 1; i < lines.size(); ++i) {
    smatch m;
    if (regex_search(lines[i], m, def))
      add(m[1]);
    else if (regex_search(lines[i], m, label))
      add(m[1]);
  }
  for (string &l : lines) {
    string o;
    size_t pos = 0;
    for (sregex_iterator i(l.begin(), l.end(), tok), e; i != e; ++i) {
      auto m = *i;
      o += l.substr(pos, m.position() - pos);
      string name = m[1];
      o += ids.count(name) ? "%" + ids[name] : m.str();
      pos = m.position() + m.length();
    }
    o += l.substr(pos);
    l = o;
  }
  string out;
  for (const auto &l : lines)
    out += l + "\n";
  return out;
}
// Function bodies only name the data they use, so a changed string, table or
// initial value would go unnoticed unless the definitions are compared too.
static string withData(const string &text, const map<string, string> &globals,
                       string &appended, set<string> &seen) {
  static const regex token(R"re(c"[^"]*"|@("[^"]+"|[-A-Za-z$._0-9]+))re");
  // String literals, lookup tables and the like: the compiler picks their
  // names, so only the contents matter.
  static const regex unnamed("^(private|internal) unnamed_addr constant .*");
  string out;
  size_t pos = 0;
  for (sregex_iterator i(text.begin(), text.end(), token), e; i != e; ++i) {
    const smatch &m = *i;
    if (!m[1].matched)
      continue;
    const string name = m[1];
    auto it = globals.find(name);
    if (it == globals.end())
      continue;
    out += text.substr(pos, m.position() - pos);
    pos = m.position() + m.length();
    if (regex_match(it->second, unnamed)) {
      out += "{" + withData(it->second, globals, appended, seen) + "}";
    } else {
      out += m.str();
      if (seen.insert(name).second) {
        string value = withData(it->second, globals, appended, seen);
        appended += "@" + name + " = " + value + "\n";
      }
    }
  }
  return out + text.substr(pos);
}

// Replace "#N" with what group N says: the numbers shift between builds.
static string withAttributes(const string &line, const map<string, string> &groups) {
  static const regex token(R"re(c"[^"]*"|"[^"]*"| #([0-9]+))re");
  string out;
  size_t pos = 0;
  for (sregex_iterator i(line.begin(), line.end(), token), e; i != e; ++i) {
    if (!(*i)[1].matched) continue;
    auto it = groups.find((*i)[1]);
    if (it == groups.end()) continue;
    out += line.substr(pos, i->position() - pos) + " {" + it->second + "}";
    pos = i->position() + i->length();
  }
  return out + line.substr(pos);
}

map<string, string> functions(const string &ir) {
  map<string, string> out, globals, groups, attributes;
  static const regex group("^attributes #([0-9]+) = \\{ (.*) \\}$");
  {
    istringstream all(ir);
    for (string l; getline(all, l);) {
      smatch g;
      if (l.rfind("attributes #", 0) == 0 && regex_match(l, g, group))
        groups[g[1]] = g[2];
    }
  }
  static const regex ownGroup(" #([0-9]+)(?=[^\"]*\\{$)");
  string assembly;
  bool inAssembly = false;
  istringstream in(ir);
  string line, body, name;
  bool inside = false;
  static const regex start("^define .*@((?:\"[^\"]+\"|[-A-Za-z$._0-9]+))\\(");
  static const regex global("^@(\"[^\"]+\"|[-A-Za-z$._0-9]+) = (.*)$");
  static const regex metadata(", ![A-Za-z][A-Za-z0-9_.]* ![0-9]+");
  smatch m;
  while (getline(in, line)) {
    if (!inside) {
      if (regex_search(line, m, start)) {
        name = m[1];
        body = line + "\n";
        inside = true;
        smatch g;
        if (regex_search(line, g, ownGroup) && groups.count(g[1]))
          attributes[name] = "attributes " + groups.at(g[1]) + "\n";
      } else if (line.rfind("module asm", 0) == 0) {
        // Newer Clang lists the text on the indented lines that follow.
        assembly += "module asm " + trim(line.substr(10)) + "\n";
        inAssembly = true;
      } else if (inAssembly && line.rfind("    \"", 0) == 0) {
        assembly += "module asm " + trim(line) + "\n";
      } else if (regex_match(line, m, global)) {
        globals[m[1]] = regex_replace(string(m[2]), metadata, "");
      }
    } else {
      // Call sites carry attribute groups too.
      body += (line.find(" #") == string::npos ? line : withAttributes(line, groups)) + "\n";
      if (trim(line) == "}") {
        out[name] = normalize(body);
        inside = false;
      }
    }
  }
  for (auto &[function, text] : out) {
    string appended;
    set<string> seen;
    text = withData(text, globals, appended, seen) + appended + attributes[function];
  }
  if (!assembly.empty())
    out["module asm"] = assembly;
  // Exported data, and the constructor lists, matter even if nothing here uses them.
  static const regex local("^(private|internal|external|extern_weak|linkonce|linkonce_odr|available_externally) .*");
  for (const auto &[global_name, value] : globals) {
    if (regex_match(value, local))
      continue;
    string appended;
    set<string> seen{global_name};
    string text = "@" + global_name + " = " + withData(value, globals, appended, seen) + "\n";
    out[global_name] = text + appended;
  }
  return out;
}

// LLVM IR writes a backslash as \\ and other special bytes as \XX (hex).
static string unescape(const string &s) {
  string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '\\') out += s[i];
    else if (i + 1 < s.size() && s[i + 1] == '\\') out += s[i++];
    else if (i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
      out += static_cast<char>(stoi(s.substr(i + 1, 2), nullptr, 16));
      i += 2;
    } else out += s[i];
  }
  return out;
}

map<string, pair<fs::path, int>> definingFiles(const string &ir) {
  map<string, fs::path> files;
  map<string, fs::path> diFiles;
  map<string, pair<string, int>> scopes;
  regex fileRe(R"re(^!([0-9]+) = !DIFile\(filename: "([^"]*)", directory: "([^"]*)")re");
  regex scopeRe(R"(^!([0-9]+) = (?:distinct )?!DISubprogram\(.*\bfile: !([0-9]+), line: ([0-9]+))");
  regex defineRe(R"(^define .*@((?:"[^"]+"|[-A-Za-z$._0-9]+))\(.*!dbg !([0-9]+))");
  istringstream in(ir);
  string line;
  smatch m;
  while (getline(in, line)) {
    if (regex_search(line, m, fileRe))
      diFiles[m[1]] = fs::path(unescape(m[3])) / unescape(m[2]);
    else if (regex_search(line, m, scopeRe))
      scopes[m[1]] = {m[2], stoi(m[3])};
    else if (regex_search(line, m, defineRe))
      files[m[1]] = fs::path("@scope:" + string(m[2]));
  }
  map<string, pair<fs::path, int>> out;
  for (auto &[name, path] : files) {
    string scope = path.string().substr(7);
    auto it = scopes.find(scope);
    if (it != scopes.end() && diFiles.count(it->second.first))
      out[name] = {diFiles.at(it->second.first), it->second.second};
  }
  return out;
}
