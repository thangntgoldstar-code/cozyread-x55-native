#pragma once

#include "Types.hpp"
#include <string>

namespace cozy {

std::string normalizeVi(const std::string& text);
std::string getWordInitials(const std::string& text);
bool matchesBookSearch(const BookItem& book, const std::string& rawQuery);

// UTF-8 helpers
std::string toLowerVi(const std::string& text);
int compareVi(const std::string& a, const std::string& b);
std::string formatNumberVi(int64_t n);

} // namespace cozy
