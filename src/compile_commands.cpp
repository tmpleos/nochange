#include "nochange.h"
#include <cctype>
#include <fstream>
#include <regex>
#include <stdexcept>
using namespace std;

static string read(const fs::path &p) {
  ifstream in(p);
  if (!in)
    throw runtime_error("cannot read " + p.string());
  return string(istreambuf_iterator<char>(in), {});
}
static string decode(const string &s) {
  string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      char c = s[++i];
      o += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
    } else
      o += s[i];
  }
  return o;
}
static string field(const string &obj, const string &name) {
  regex r("\\\"" + name + "\\\"\\s*:\\s*\\\"((?:\\\\.|[^\\\"\\\\])*)\\\"");
  smatch m;
  return regex_search(obj, m, r) ? decode(m[1]) : "";
}
static vector<string> arrayField(const string &obj, const string &name) {
  vector<string> v;
  size_t p = obj.find("\"" + name + "\"");
  if (p == string::npos)
    return v;
  p = obj.find('[', p);
  if (p == string::npos)
    return v;
  for (++p; p < obj.size();) {
    while (p < obj.size() &&
           (isspace(static_cast<unsigned char>(obj[p])) || obj[p] == ','))
      ++p;
    if (p >= obj.size() || obj[p] == ']')
      break;
    if (obj[p++] != '"')
      break;
    string item;
    bool esc = false;
    for (; p < obj.size(); ++p) {
      char c = obj[p];
      if (esc) {
        item += '\\';
        item += c;
        esc = false;
      } else if (c == '\\')
        esc = true;
      else if (c == '"') {
        ++p;
        break;
      } else
        item += c;
    }
    v.push_back(decode(item));
  }
  return v;
}
static vector<string> shellWords(const string &s) {
  vector<string> v;
  string w;
  char q = 0;
  bool esc = false, active = false;
  for (char c : s) {
    if (esc) {
      w += c;
      esc = false;
      active = true;
    } else if (c == '\\' && q != '\'')
      esc = true;
    else if (q) {
      if (c == q)
        q = 0;
      else
        w += c;
    } else if (c == '\'' || c == '"') {
      q = c;
      active = true;
    } else if (isspace(static_cast<unsigned char>(c))) {
      if (active) {
        v.push_back(w);
        w.clear();
        active = false;
      }
    } else {
      w += c;
      active = true;
    }
  }
  if (active)
    v.push_back(w);
  return v;
}
vector<Entry> database(const fs::path &root) {
  fs::path db = root / "compile_commands.json";
  if (!fs::exists(db))
    return {};
  string s = read(db);
  vector<Entry> out;
  bool inString = false, esc = false;
  int depth = 0;
  size_t start = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (inString) {
      if (esc)
        esc = false;
      else if (c == '\\')
        esc = true;
      else if (c == '"')
        inString = false;
      continue;
    }
    if (c == '"') {
      inString = true;
      continue;
    }
    if (c == '{') {
      if (depth++ == 0)
        start = i;
    } else if (c == '}' && --depth == 0) {
      string o = s.substr(start, i - start + 1);
      Entry e;
      e.directory = field(o, "directory");
      if (e.directory.empty())
        e.directory = root;
      else if (e.directory.is_relative())
        e.directory = root / e.directory;
      e.file = field(o, "file");
      if (e.file.is_relative())
        e.file = e.directory / e.file;
      e.args = arrayField(o, "arguments");
      if (e.args.empty())
        e.args = shellWords(field(o, "command"));
      if (!e.file.empty()) {
        out.push_back(e);
      }
    }
  }
  return out;
}
vector<string> flags(const Entry *e, const fs::path &file,
                     const fs::path &root) {
  vector<string> out;
  if (!e)
    return out;
  const auto &a = e->args;
  for (size_t i = 1; i < a.size(); ++i) {
    string x = a[i];
    if (x == "-o" || x == "-c" || x == "-S" || x == "-emit-llvm") {
      if (x == "-o" && i + 1 < a.size())
        ++i;
      continue;
    }
    if (x == file.string() || x == e->file.string() ||
        x == e->file.filename().string() || x == "-O0" || x == "-O1" ||
        x == "-O2" || x == "-O3" || x == "-Og" || x == "-Os" || x == "-Oz")
      continue;
    if (x.rfind("-o", 0) == 0 && x.size() > 2)
      continue;
    if (x == "-I" && i + 1 < a.size()) {
      fs::path p = a[++i];
      out.push_back(
          "-I" + (p.is_relative() ? (e->directory / p).string() : p.string()));
      continue;
    }
    if (x.rfind("-I", 0) == 0 && x.size() > 2) {
      fs::path p = x.substr(2);
      out.push_back(
          "-I" + (p.is_relative() ? (e->directory / p).string() : p.string()));
      continue;
    }
    if ((x == "-isystem" || x == "-iquote" || x == "-idirafter" ||
         x == "-include" || x == "-D" || x == "-U" || x == "-isysroot" ||
         x == "-target" || x == "-x") && i + 1 < a.size()) {
      string value = a[++i];
      if (x[1] == 'i' && fs::path(value).is_relative() &&
          fs::exists(e->directory / value))
        value = (e->directory / value).string();
      out.push_back(x);
      out.push_back(value);
      continue;
    }
    if (x.rfind("-", 0) == 0)
      out.push_back(x);
  }
  (void)root;
  return out;
}
