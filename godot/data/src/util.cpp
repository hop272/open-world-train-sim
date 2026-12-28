#include "internal.hpp"

#include <algorithm>
#include <cctype>

namespace ow {

std::string trim(const std::string& s) {
  std::size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

std::string lower(std::string s) {
  for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool starts_with(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }

bool ends_with(const std::string& s, const std::string& p) {
  return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

bool is_yes(const std::string& v) {
  std::string l = lower(trim(v));
  return l == "yes" || l == "true" || l == "1";
}

bool is_no_or_empty(const std::string& v) {
  std::string l = lower(trim(v));
  return l.empty() || l == "no" || l == "false" || l == "0";
}

}  // namespace ow
