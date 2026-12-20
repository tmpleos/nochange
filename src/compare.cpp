#include "nochange.h"
#include <cstdint>
#include <optional>
#include <regex>
#include <set>
using namespace std;

static uint64_t hashIR(const string &s) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}
Result compare(const Functions &before, const Functions &after,
               const string &ignore) {
  Result result;
  optional<regex> ignored;
  if (!ignore.empty())
    ignored.emplace(ignore);
  set<string> names;
  for (const auto &[name, _] : before)
    names.insert(name);
  for (const auto &[name, _] : after)
    names.insert(name);
  for (const auto &name : names) {
    if (ignored && regex_search(name, *ignored))
      continue;
    auto b = before.find(name), a = after.find(name);
    string status =
        b == before.end()  ? "added"
        : a == after.end() ? "removed"
        : (hashIR(b->second) == hashIR(a->second) && b->second == a->second)
            ? "identical-after-compile"
            : "changed";
    result.status[name] = status;
    result.counts[status]++;
  }
  result.changed = result.counts["changed"] || result.counts["added"] ||
                   result.counts["removed"];
  return result;
}
