#include "Search.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_map>

namespace cozy {

namespace {

// Decode one UTF-8 codepoint from str[idx] and advance idx
uint32_t nextUtf8(const std::string& s, size_t& i) {
  unsigned char c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    i += 1;
    return c;
  }
  uint32_t cp = 0;
  size_t len = 0;
  if ((c & 0xE0) == 0xC0) {
    cp = c & 0x1F;
    len = 2;
  } else if ((c & 0xF0) == 0xE0) {
    cp = c & 0x0F;
    len = 3;
  } else if ((c & 0xF8) == 0xF0) {
    cp = c & 0x07;
    len = 4;
  } else {
    i += 1;
    return '?';
  }
  if (i + len > s.size()) {
    i = s.size();
    return '?';
  }
  for (size_t k = 1; k < len; ++k) {
    unsigned char cc = static_cast<unsigned char>(s[i + k]);
    if ((cc & 0xC0) != 0x80) {
      i += 1;
      return '?';
    }
    cp = (cp << 6) | (cc & 0x3F);
  }
  i += len;
  return cp;
}

char foldViCodepoint(uint32_t cp) {
  if (cp >= 'A' && cp <= 'Z') return static_cast<char>(cp - 'A' + 'a');
  if ((cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')) return static_cast<char>(cp);
  if (cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r') return ' ';

  // Vietnamese & Latin-1/Extended-A/B folding
  switch (cp) {
    // a
    case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: case 0x00C4: case 0x00C5:
    case 0x00E0: case 0x00E1: case 0x00E2: case 0x00E3: case 0x00E4: case 0x00E5:
    case 0x0102: case 0x0103:
    case 0x1EA0: case 0x1EA1: case 0x1EA2: case 0x1EA3: case 0x1EA4: case 0x1EA5:
    case 0x1EA6: case 0x1EA7: case 0x1EA8: case 0x1EA9: case 0x1EAA: case 0x1EAB:
    case 0x1EAC: case 0x1EAD: case 0x1EAE: case 0x1EAF: case 0x1EB0: case 0x1EB1:
    case 0x1EB2: case 0x1EB3: case 0x1EB4: case 0x1EB5: case 0x1EB6: case 0x1EB7:
      return 'a';
    // d
    case 0x0110: case 0x0111:
      return 'd';
    // e
    case 0x00C8: case 0x00C9: case 0x00CA: case 0x00CB:
    case 0x00E8: case 0x00E9: case 0x00EA: case 0x00EB:
    case 0x1EB8: case 0x1EB9: case 0x1EBA: case 0x1EBB: case 0x1EBC: case 0x1EBD:
    case 0x1EBE: case 0x1EBF: case 0x1EC0: case 0x1EC1: case 0x1EC2: case 0x1EC3:
    case 0x1EC4: case 0x1EC5: case 0x1EC6: case 0x1EC7:
      return 'e';
    // i
    case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF:
    case 0x00EC: case 0x00ED: case 0x00EE: case 0x00EF:
    case 0x1EC8: case 0x1EC9: case 0x1ECA: case 0x1ECB:
      return 'i';
    // o
    case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: case 0x00D6:
    case 0x00F2: case 0x00F3: case 0x00F4: case 0x00F5: case 0x00F6:
    case 0x01A0: case 0x01A1:
    case 0x1ECC: case 0x1ECD: case 0x1ECE: case 0x1ECF: case 0x1ED0: case 0x1ED1:
    case 0x1ED2: case 0x1ED3: case 0x1ED4: case 0x1ED5: case 0x1ED6: case 0x1ED7:
    case 0x1ED8: case 0x1ED9: case 0x1EDA: case 0x1EDB: case 0x1EDC: case 0x1EDD:
    case 0x1EDE: case 0x1EDF: case 0x1EE0: case 0x1EE1: case 0x1EE2: case 0x1EE3:
      return 'o';
    // u
    case 0x00D9: case 0x00DA: case 0x00DB: case 0x00DC:
    case 0x00F9: case 0x00FA: case 0x00FB: case 0x00FC:
    case 0x01AF: case 0x01B0:
    case 0x1EE4: case 0x1EE5: case 0x1EE6: case 0x1EE7: case 0x1EE8: case 0x1EE9:
    case 0x1EEA: case 0x1EEB: case 0x1EEC: case 0x1EED: case 0x1EEE: case 0x1EEF:
    case 0x1EF0: case 0x1EF1:
      return 'u';
    // y
    case 0x00DD: case 0x00FD: case 0x00FF:
    case 0x1EF2: case 0x1EF3: case 0x1EF4: case 0x1EF5: case 0x1EF6: case 0x1EF7:
    case 0x1EF8: case 0x1EF9:
      return 'y';
    default:
      // Combining diacritics range: ignore (return 0)
      if (cp >= 0x0300 && cp <= 0x036F) return 0;
      return ' ';
  }
}

} // namespace

std::string normalizeVi(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  bool lastSpace = true;
  size_t i = 0;
  while (i < text.size()) {
    uint32_t cp = nextUtf8(text, i);
    char ch = foldViCodepoint(cp);
    if (ch == 0) continue;
    if (ch == ' ') {
      if (!lastSpace) {
        out.push_back(' ');
        lastSpace = true;
      }
    } else {
      out.push_back(ch);
      lastSpace = false;
    }
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

std::string getWordInitials(const std::string& text) {
  std::string norm = normalizeVi(text);
  if (norm.empty()) return {};
  std::string out;
  bool takeNext = true;
  for (char c : norm) {
    if (c == ' ') {
      takeNext = true;
    } else if (takeNext) {
      out.push_back(c);
      takeNext = false;
    }
  }
  return out;
}

bool matchesBookSearch(const BookItem& book, const std::string& rawQuery) {
  std::string qWords = normalizeVi(rawQuery);
  std::string q;
  q.reserve(qWords.size());
  for (char c : qWords) {
    if (c != ' ') q.push_back(c);
  }
  if (q.empty()) return true;

  std::string titleNorm = normalizeVi(book.title);
  std::string authorNorm = normalizeVi(book.author);
  std::string titleInitials = getWordInitials(book.title);
  std::string authorInitials = getWordInitials(book.author);

  if (titleNorm.find(qWords) != std::string::npos) return true;
  if (authorNorm.find(qWords) != std::string::npos) return true;
  if (titleInitials.rfind(q, 0) == 0) return true;
  if (titleInitials.find(q) != std::string::npos) return true;
  if (authorInitials.rfind(q, 0) == 0) return true;
  return false;
}

std::string toLowerVi(const std::string& text) {
  return normalizeVi(text);
}

int compareVi(const std::string& a, const std::string& b) {
  std::string na = normalizeVi(a);
  std::string nb = normalizeVi(b);
  if (na < nb) return -1;
  if (na > nb) return 1;
  if (a < b) return -1;
  if (a > b) return 1;
  return 0;
}

std::string formatNumberVi(int64_t n) {
  std::string s = std::to_string(n);
  int insertPos = static_cast<int>(s.length()) - 3;
  while (insertPos > 0) {
    s.insert(static_cast<size_t>(insertPos), ".");
    insertPos -= 3;
  }
  return s;
}

} // namespace cozy
