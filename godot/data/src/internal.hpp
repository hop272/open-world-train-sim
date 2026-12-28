#pragma once

#include <string>

namespace ow {

std::string trim(const std::string& s);
std::string lower(std::string s);
bool starts_with(const std::string& s, const std::string& p);
bool ends_with(const std::string& s, const std::string& p);

// Split "a;b;c" style tags.
bool tag_in(const std::string& value, const char* const* list, int count);
bool is_yes(const std::string& v);
bool is_no_or_empty(const std::string& v);

}  // namespace ow
