#include "nochange.h"
#include <regex>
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
map<string, string> functions(const string &ir) {
  map<string, string> out;
  istringstream in(ir);
  string line, body, name;
  bool inside = false;
  regex start("^define .*@((?:\\\"[^\\\"]+\\\"|[-A-Za-z$._0-9]+))\\(");
  smatch m;
  while (getline(in, line)) {
    if (!inside) {
      if (regex_search(line, m, start)) {
        name = m[1];
        body = line + "\n";
        inside = true;
      }
    } else {
      body += line + "\n";
      if (trim(line) == "}") {
        out[name] = normalize(body);
        inside = false;
      }
    }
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
      diFiles[m[1]] = fs::path(string(m[3])) / string(m[2]);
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
