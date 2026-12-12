#include "BookStore.hpp"
#include "Search.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <sys/stat.h>

#include <nlohmann/json.hpp>
#include <miniz.h>
#include <mupdf/fitz.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include <stb_image.h>

#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace cozy {

namespace {

const ColorRGBA PALETTE_BG[5] = {
  {0x2c, 0x3e, 0x35, 255},
  {0x0e, 0x1d, 0x2f, 255},
  {0x4a, 0x18, 0x20, 255},
  {0x16, 0x30, 0x24, 255},
  {0x3f, 0x23, 0x16, 255},
};
const ColorRGBA PALETTE_ACCENT[5] = {
  {0xd9, 0xa4, 0x41, 255},
  {0x38, 0xbd, 0xf8, 255},
  {0xf4, 0xc4, 0x7f, 255},
  {0x4a, 0xde, 0x80, 255},
  {0xfb, 0x92, 0x3c, 255},
};
const ColorRGBA PALETTE_AMBIENT[5] = {
  {217, 164, 65, 71},
  {56, 189, 248, 71},
  {244, 196, 127, 64},
  {74, 222, 128, 64},
  {251, 146, 60, 66},
};
const FallbackMotif PALETTE_MOTIF[5] = {
  FallbackMotif::River,
  FallbackMotif::Sky,
  FallbackMotif::Crimson,
  FallbackMotif::Zen,
  FallbackMotif::Autumn,
};

std::string toLowerAscii(std::string s) {
  for (char& c : s) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return s;
}

bool endsWithCI(const std::string& s, const std::string& suffix) {
  if (s.size() < suffix.size()) return false;
  return toLowerAscii(s.substr(s.size() - suffix.size())) == toLowerAscii(suffix);
}

bool isImageExt(const std::string& extLower) {
  return extLower == ".jpg" || extLower == ".jpeg" || extLower == ".png" ||
         extLower == ".webp" || extLower == ".gif" || extLower == ".bmp";
}

bool isSupportedBookExt(const std::string& extLower) {
  return extLower == ".epub" || extLower == ".cbz" || extLower == ".pdf" || extLower == ".txt";
}

bool isContainedPath(const fs::path& baseDir, const fs::path& target) {
  std::error_code ec;
  fs::path b = fs::weakly_canonical(baseDir, ec);
  fs::path t = fs::weakly_canonical(target, ec);
  auto bit = b.begin();
  auto tit = t.begin();
  for (; bit != b.end() && tit != t.end(); ++bit, ++tit) {
    if (*bit != *tit) return false;
  }
  return bit == b.end();
}

// Stable 64-bit FNV-1a hash formatted as 16 hex chars
std::string hashId(const std::string& relPath) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : relPath) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  char buf[17];
  std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
  return std::string(buf);
}

std::string slugFolderId(const std::string& folderName) {
  if (folderName.empty() || folderName == "Thư mục gốc") return "root_books";
  std::string norm = normalizeVi(folderName);
  std::string out = "dir_";
  bool lastUnderscore = true;
  for (char c : norm) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      out.push_back(c);
      lastUnderscore = false;
    } else if (!lastUnderscore) {
      out.push_back('_');
      lastUnderscore = true;
    }
  }
  if (!out.empty() && out.back() == '_') out.pop_back();
  if (out == "dir_") return "dir_" + hashId(folderName).substr(0, 8);
  return out;
}

std::string cleanBookTitle(const std::string& filename) {
  std::string stem = fs::path(filename).stem().string();
  for (char& c : stem) {
    if (c == '_') c = ' ';
  }
  size_t start = stem.find_first_not_of(" \t\r\n");
  if (start == std::string::npos) return filename;
  size_t end = stem.find_last_not_of(" \t\r\n");
  return stem.substr(start, end - start + 1);
}

std::string readFileString(const std::string& path) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs) return {};
  std::ostringstream oss;
  oss << ifs.rdbuf();
  return oss.str();
}

bool readFileBytes(const std::string& path, std::vector<uint8_t>& out) {
  std::ifstream ifs(path, std::ios::binary | std::ios::ate);
  if (!ifs) return false;
  auto sz = ifs.tellg();
  if (sz <= 0) return false;
  out.resize(static_cast<size_t>(sz));
  ifs.seekg(0);
  ifs.read(reinterpret_cast<char*>(out.data()), sz);
  return ifs.good() || ifs.eof();
}

void writeJsonAtomic(const std::string& filePath, const json& j) {
  std::error_code ec;
  fs::create_directories(fs::path(filePath).parent_path(), ec);
  std::string tmp = filePath + ".tmp";
  {
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return;
    ofs << j.dump(2);
  }
  fs::rename(tmp, filePath, ec);
}

json readJsonSafe(const std::string& filePath, const json& fallback) {
  std::string s = readFileString(filePath);
  if (s.empty()) return fallback;
  try {
    json parsed = json::parse(s);
    return parsed.is_null() ? fallback : parsed;
  } catch (...) {
    return fallback;
  }
}

std::string jStr(const json& o, const char* k, const std::string& def = "") {
  if (!o.is_object() || !o.contains(k)) return def;
  const auto& v = o[k];
  return v.is_string() ? v.get<std::string>() : def;
}

int jInt(const json& o, const char* k, int def = 0) {
  if (!o.is_object() || !o.contains(k)) return def;
  const auto& v = o[k];
  return v.is_number() ? static_cast<int>(std::llround(v.get<double>())) : def;
}

int64_t jI64(const json& o, const char* k, int64_t def = 0) {
  if (!o.is_object() || !o.contains(k)) return def;
  const auto& v = o[k];
  if (v.is_number_integer()) return v.get<int64_t>();
  if (v.is_number()) return static_cast<int64_t>(std::llround(v.get<double>()));
  return def;
}

float jFlt(const json& o, const char* k, float def = 0.0f) {
  if (!o.is_object() || !o.contains(k)) return def;
  const auto& v = o[k];
  return v.is_number() ? static_cast<float>(v.get<double>()) : def;
}

bool jBool(const json& o, const char* k, bool def = false) {
  if (!o.is_object() || !o.contains(k)) return def;
  const auto& v = o[k];
  return v.is_boolean() ? v.get<bool>() : def;
}

uint8_t jValU8(const json& v, uint8_t def = 0) {
  if (!v.is_number()) return def;
  int x = static_cast<int>(std::llround(v.get<double>()));
  return static_cast<uint8_t>(std::clamp(x, 0, 255));
}

std::string truncateUtf8Bytes(const std::string& s, size_t maxBytes) {
  if (s.size() <= maxBytes) return s;
  size_t cut = maxBytes;
  while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) {
    --cut;
  }
  return s.substr(0, cut);
}

void appendUtf8(std::string& out, uint32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::string decodeHtmlEntities(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    if (s[i] == '&') {
      size_t semi = s.find(';', i + 1);
      if (semi != std::string::npos && semi - i <= 10) {
        std::string ent = s.substr(i + 1, semi - i - 1);
        std::string low = toLowerAscii(ent);
        if (low == "nbsp") { out.push_back(' '); i = semi + 1; continue; }
        if (low == "amp")  { out.push_back('&'); i = semi + 1; continue; }
        if (low == "lt")   { out.push_back('<'); i = semi + 1; continue; }
        if (low == "gt")   { out.push_back('>'); i = semi + 1; continue; }
        if (low == "quot") { out.push_back('"'); i = semi + 1; continue; }
        if (low == "apos" || low == "#39") { out.push_back('\''); i = semi + 1; continue; }
        if (low == "ndash" || low == "#8211") { appendUtf8(out, 0x2013); i = semi + 1; continue; }
        if (low == "mdash" || low == "#8212") { appendUtf8(out, 0x2014); i = semi + 1; continue; }
        if (low == "hellip" || low == "#8230") { appendUtf8(out, 0x2026); i = semi + 1; continue; }
        if (low == "lsquo" || low == "#8216") { appendUtf8(out, 0x2018); i = semi + 1; continue; }
        if (low == "rsquo" || low == "#8217") { appendUtf8(out, 0x2019); i = semi + 1; continue; }
        if (low == "ldquo" || low == "#8220") { appendUtf8(out, 0x201C); i = semi + 1; continue; }
        if (low == "rdquo" || low == "#8221") { appendUtf8(out, 0x201D); i = semi + 1; continue; }
        if (low == "laquo" || low == "#171")  { appendUtf8(out, 0x00AB); i = semi + 1; continue; }
        if (low == "raquo" || low == "#187")  { appendUtf8(out, 0x00BB); i = semi + 1; continue; }
        if (low.size() > 1 && low[0] == '#') {
          uint32_t cp = 0;
          try {
            if (low[1] == 'x') cp = static_cast<uint32_t>(std::stoul(low.substr(2), nullptr, 16));
            else cp = static_cast<uint32_t>(std::stoul(low.substr(1), nullptr, 10));
            if (cp > 0 && cp <= 0x10FFFF) {
              appendUtf8(out, cp);
              i = semi + 1;
              continue;
            }
          } catch (...) {}
        }
      }
    }
    out.push_back(s[i++]);
  }
  return out;
}

std::string collapseWhitespace(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  bool prevSpace = true;
  for (unsigned char c : s) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
      if (!prevSpace) {
        out.push_back(' ');
        prevSpace = true;
      }
    } else {
      out.push_back(static_cast<char>(c));
      prevSpace = false;
    }
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

size_t utf8CharLength(const std::string& s) {
  size_t count = 0;
  for (unsigned char c : s) {
    if ((c & 0xC0) != 0x80) ++count;
  }
  return count;
}

std::string extractXmlTagText(const std::string& xml, const std::string& tagName) {
  std::string low = toLowerAscii(xml);
  std::string openPat = "<" + toLowerAscii(tagName);
  size_t pos = low.find(openPat);
  if (pos == std::string::npos) return {};
  size_t gt = low.find('>', pos + openPat.size());
  if (gt == std::string::npos) return {};
  std::string closePat = "</" + toLowerAscii(tagName) + ">";
  size_t closePos = low.find(closePat, gt + 1);
  if (closePos == std::string::npos) return {};
  std::string inner = xml.substr(gt + 1, closePos - (gt + 1));
  // Strip any nested tags
  std::string clean;
  bool inTag = false;
  for (char c : inner) {
    if (c == '<') inTag = true;
    else if (c == '>') inTag = false;
    else if (!inTag) clean.push_back(c);
  }
  return collapseWhitespace(decodeHtmlEntities(clean));
}

std::string getAttrValue(const std::string& attrs, const std::string& attrName) {
  std::string low = toLowerAscii(attrs);
  std::string nameLow = toLowerAscii(attrName);
  size_t pos = 0;
  while ((pos = low.find(nameLow, pos)) != std::string::npos) {
    bool validStart = (pos == 0 ||
                       std::isspace(static_cast<unsigned char>(low[pos - 1])) ||
                       low[pos - 1] == '"' ||
                       low[pos - 1] == '\'');
    if (validStart) {
      size_t cur = pos + nameLow.size();
      while (cur < attrs.size() && std::isspace(static_cast<unsigned char>(attrs[cur]))) ++cur;
      if (cur < attrs.size() && attrs[cur] == '=') {
        ++cur;
        while (cur < attrs.size() && std::isspace(static_cast<unsigned char>(attrs[cur]))) ++cur;
        if (cur < attrs.size() && (attrs[cur] == '"' || attrs[cur] == '\'')) {
          char quote = attrs[cur];
          size_t endQ = attrs.find(quote, cur + 1);
          if (endQ != std::string::npos) {
            return decodeHtmlEntities(attrs.substr(cur + 1, endQ - cur - 1));
          }
        }
      }
    }
    pos += 1;
  }
  return {};
}

std::string urlDecode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      int val = 0;
      if (std::sscanf(s.substr(i + 1, 2).c_str(), "%x", &val) == 1) {
        out.push_back(static_cast<char>(val));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i]);
  }
  return out;
}

std::string normalizeZipKey(std::string p) {
  for (char& c : p) {
    if (c == '\\') c = '/';
  }
  std::string collapsed;
  collapsed.reserve(p.size());
  for (char c : p) {
    if (c == '/' && !collapsed.empty() && collapsed.back() == '/') continue;
    collapsed.push_back(c);
  }
  while (collapsed.rfind("./", 0) == 0) collapsed.erase(0, 2);
  while (!collapsed.empty() && collapsed[0] == '/') collapsed.erase(collapsed.begin());
  return toLowerAscii(collapsed);
}

std::string resolveZipPosixPath(const std::string& baseDir, const std::string& href) {
  std::string clean = href;
  for (char& c : clean) {
    if (c == '\\') c = '/';
  }
  size_t hashPos = clean.find('#');
  if (hashPos != std::string::npos) clean = clean.substr(0, hashPos);
  size_t qPos = clean.find('?');
  if (qPos != std::string::npos) clean = clean.substr(0, qPos);
  size_t s0 = clean.find_first_not_of(" \t\r\n");
  if (s0 == std::string::npos) return {};
  size_t s1 = clean.find_last_not_of(" \t\r\n");
  clean = urlDecode(clean.substr(s0, s1 - s0 + 1));
  std::string cleanLow = toLowerAscii(clean);
  if (cleanLow.rfind("http://", 0) == 0 || cleanLow.rfind("https://", 0) == 0 || cleanLow.rfind("data:", 0) == 0) {
    return {};
  }

  std::string baseClean = baseDir;
  for (char& c : baseClean) {
    if (c == '\\') c = '/';
  }
  fs::path p = (baseClean.empty() || baseClean == ".") ? fs::path(clean) : (fs::path(baseClean) / clean);
  std::string norm = p.lexically_normal().generic_string();
  while (norm.rfind("./", 0) == 0) norm.erase(0, 2);
  while (!norm.empty() && norm[0] == '/') norm.erase(norm.begin());
  return norm;
}

struct HtmlRawBlock {
  bool isImage = false;
  std::string text;
  std::string rawHref;
};

void extractHtmlBlocks(const std::string& htmlRaw,
                       std::string& outHeading,
                       std::vector<HtmlRawBlock>& outBlocks) {
  outHeading.clear();
  outBlocks.clear();
  std::string html = htmlRaw;
  if (html.size() >= 3 &&
      static_cast<unsigned char>(html[0]) == 0xEF &&
      static_cast<unsigned char>(html[1]) == 0xBB &&
      static_cast<unsigned char>(html[2]) == 0xBF) {
    html.erase(0, 3);
  }

  // Extract first h1..h3 inside body (or document) as heading
  std::string low = toLowerAscii(html);
  size_t bodyStart = 0;
  size_t bodyEnd = html.size();
  size_t bOpen = low.find("<body");
  if (bOpen != std::string::npos) {
    size_t bGt = low.find('>', bOpen);
    if (bGt != std::string::npos) bodyStart = bGt + 1;
    size_t bClose = low.find("</body>", bodyStart);
    if (bClose != std::string::npos) bodyEnd = bClose;
  }

  for (const char* htag : {"<h1", "<h2", "<h3"}) {
    size_t p = low.find(htag, bodyStart);
    if (p != std::string::npos && p < bodyEnd) {
      size_t gt = low.find('>', p);
      std::string closeTag = std::string("</") + (htag + 1) + ">";
      size_t end = (gt != std::string::npos) ? low.find(closeTag, gt + 1) : std::string::npos;
      if (end != std::string::npos && end <= bodyEnd) {
        std::string inner = html.substr(gt + 1, end - gt - 1);
        std::string clean;
        bool inT = false;
        for (char c : inner) {
          if (c == '<') inT = true;
          else if (c == '>') { inT = false; }
          else if (!inT) clean.push_back(c);
        }
        outHeading = collapseWhitespace(decodeHtmlEntities(clean));
        if (!outHeading.empty()) break;
      }
    }
  }

  std::string text;
  text.reserve(bodyEnd - bodyStart);
  auto flushPendingText = [&]() {
    if (text.empty()) return;
    std::string decoded = decodeHtmlEntities(text);
    std::istringstream iss(decoded);
    std::string line;
    while (std::getline(iss, line)) {
      std::string c = collapseWhitespace(line);
      if (!c.empty()) {
        HtmlRawBlock blk;
        blk.isImage = false;
        blk.text = std::move(c);
        outBlocks.push_back(std::move(blk));
      }
    }
    text.clear();
  };

  int skipDepth = 0;
  for (size_t i = bodyStart; i < bodyEnd;) {
    if (html[i] == '<') {
      if (i + 3 < bodyEnd && html.compare(i, 4, "<!--") == 0) {
        size_t commEnd = html.find("-->", i + 4);
        i = (commEnd == std::string::npos) ? bodyEnd : (commEnd + 3);
        continue;
      }
      size_t gt = html.find('>', i);
      if (gt == std::string::npos) break;
      bool selfClose = (gt > i + 1 && html[gt - 1] == '/');
      size_t nStart = i + 1;
      bool isClose = (nStart < gt && html[nStart] == '/');
      if (isClose) ++nStart;
      while (nStart < gt && std::isspace(static_cast<unsigned char>(html[nStart]))) ++nStart;
      size_t nEnd = nStart;
      while (nEnd < gt && !std::isspace(static_cast<unsigned char>(html[nEnd])) &&
             html[nEnd] != '/') {
        ++nEnd;
      }
      std::string tagName = toLowerAscii(html.substr(nStart, nEnd - nStart));
      size_t colon = tagName.find(':');
      if (colon != std::string::npos) tagName = tagName.substr(colon + 1);
      std::string attrs = (!isClose && nEnd < gt) ? html.substr(nEnd, gt - nEnd) : std::string();

      if (tagName == "script" || tagName == "style" || tagName == "head" ||
          tagName == "title" || tagName == "desc") {
        if (isClose) skipDepth = std::max(0, skipDepth - 1);
        else if (!selfClose) ++skipDepth;
      } else if (skipDepth == 0 && !isClose) {
        if (tagName == "img") {
          std::string src = getAttrValue(attrs, "src");
          if (src.empty()) src = getAttrValue(attrs, "data-src");
          if (!src.empty()) {
            flushPendingText();
            HtmlRawBlock imgBlk;
            imgBlk.isImage = true;
            imgBlk.rawHref = std::move(src);
            outBlocks.push_back(std::move(imgBlk));
          }
        } else if (tagName == "image") {
          std::string href = getAttrValue(attrs, "xlink:href");
          if (href.empty()) href = getAttrValue(attrs, "href");
          if (!href.empty()) {
            flushPendingText();
            HtmlRawBlock imgBlk;
            imgBlk.isImage = true;
            imgBlk.rawHref = std::move(href);
            outBlocks.push_back(std::move(imgBlk));
          }
        } else if (tagName == "object") {
          std::string dataAttr = getAttrValue(attrs, "data");
          std::string typeAttr = toLowerAscii(getAttrValue(attrs, "type"));
          std::string ext = toLowerAscii(fs::path(dataAttr).extension().string());
          if (!dataAttr.empty() &&
              (typeAttr.rfind("image/", 0) == 0 || ext == ".svg" || isImageExt(ext))) {
            flushPendingText();
            HtmlRawBlock imgBlk;
            imgBlk.isImage = true;
            imgBlk.rawHref = std::move(dataAttr);
            outBlocks.push_back(std::move(imgBlk));
          }
        } else if (tagName == "br" || tagName == "hr" ||
                   tagName == "p" || tagName == "div" ||
                   tagName == "li" || tagName == "blockquote" ||
                   tagName == "section" || tagName == "article" ||
                   tagName == "figure" || tagName == "figcaption" ||
                   tagName == "table" || tagName == "tr" || tagName == "pre" ||
                   (tagName.size() == 2 && tagName[0] == 'h' && tagName[1] >= '1' && tagName[1] <= '6')) {
          text.push_back('\n');
        } else if (tagName == "td" || tagName == "th") {
          text.push_back(' ');
        }
      } else if (skipDepth == 0 && isClose) {
        if (tagName == "p" || tagName == "div" || tagName == "li" ||
            tagName == "blockquote" || tagName == "section" || tagName == "article" ||
            tagName == "figure" || tagName == "figcaption" || tagName == "tr" ||
            tagName == "pre" ||
            (tagName.size() == 2 && tagName[0] == 'h' && tagName[1] >= '1' && tagName[1] <= '6')) {
          text.push_back('\n');
        }
      }
      i = gt + 1;
    } else {
      if (skipDepth == 0) text.push_back(html[i]);
      ++i;
    }
  }
  flushPendingText();

  if (!outHeading.empty() && outBlocks.size() > 1 &&
      !outBlocks.front().isImage && outBlocks.front().text == outHeading) {
    outBlocks.erase(outBlocks.begin());
  }
}

std::vector<BookPage> paginateParagraphs(const std::string& chapterTitle,
                                         const std::string& heading,
                                         const std::vector<std::string>& paragraphs,
                                         size_t maxChars = 1120) {
  std::vector<BookPage> pages;
  if (paragraphs.empty()) return pages;

  std::vector<std::string> bucket;
  size_t charCount = 0;

  for (const auto& p : paragraphs) {
    size_t pLen = utf8CharLength(p);
    if (pLen > maxChars && bucket.empty()) {
      std::istringstream wiss(p);
      std::string word, chunk;
      size_t chunkChars = 0;
      while (wiss >> word) {
        size_t wLen = utf8CharLength(word);
        if ((chunkChars > 0 ? chunkChars + 1 : 0) + wLen > maxChars && !chunk.empty()) {
          BookPage pg;
          pg.chapter = chapterTitle;
          if (pages.empty()) pg.heading = heading;
          pg.paragraphs.push_back(chunk);
          pages.push_back(std::move(pg));
          chunk = word;
          chunkChars = wLen;
        } else {
          if (!chunk.empty()) { chunk.push_back(' '); chunkChars += 1; }
          chunk += word;
          chunkChars += wLen;
        }
      }
      if (!chunk.empty()) {
        BookPage pg;
        pg.chapter = chapterTitle;
        if (pages.empty()) pg.heading = heading;
        pg.paragraphs.push_back(chunk);
        pages.push_back(std::move(pg));
      }
      continue;
    }

    if (charCount + pLen > maxChars && !bucket.empty()) {
      BookPage pg;
      pg.chapter = chapterTitle;
      if (pages.empty()) pg.heading = heading;
      pg.paragraphs = std::move(bucket);
      pages.push_back(std::move(pg));
      bucket.clear();
      bucket.push_back(p);
      charCount = pLen;
    } else {
      bucket.push_back(p);
      charCount += pLen;
    }
  }

  if (!bucket.empty()) {
    BookPage pg;
    pg.chapter = chapterTitle;
    if (pages.empty()) pg.heading = heading;
    pg.paragraphs = std::move(bucket);
    pages.push_back(std::move(pg));
  }
  return pages;
}

std::vector<BookPage> paginateTextBlocks(const std::string& chapterTitle,
                                         const std::string& heading,
                                         const std::vector<TextContentBlock>& blocks,
                                         size_t maxChars = 1120) {
  std::vector<BookPage> pages;
  std::vector<std::string> run;
  bool headingUsed = false;

  auto flushRun = [&]() {
    if (run.empty()) return;
    auto chunked = paginateParagraphs(chapterTitle, headingUsed ? std::string() : heading, run, maxChars);
    if (!chunked.empty()) headingUsed = true;
    pages.insert(pages.end(),
                 std::make_move_iterator(chunked.begin()),
                 std::make_move_iterator(chunked.end()));
    run.clear();
  };

  for (const auto& blk : blocks) {
    if (blk.isImage) {
      flushRun();
      BookPage imgPg;
      imgPg.chapter = chapterTitle;
      imgPg.isImagePage = true;
      imgPg.imageKey = blk.imageKey;
      pages.push_back(std::move(imgPg));
    } else if (!blk.text.empty()) {
      run.push_back(blk.text);
    }
  }
  flushRun();
  return pages;
}

int naturalCompare(const std::string& a, const std::string& b) {
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    if (std::isdigit(static_cast<unsigned char>(a[i])) &&
        std::isdigit(static_cast<unsigned char>(b[j]))) {
      uint64_t na = 0, nb = 0;
      while (i < a.size() && std::isdigit(static_cast<unsigned char>(a[i]))) {
        na = na * 10 + (a[i++] - '0');
      }
      while (j < b.size() && std::isdigit(static_cast<unsigned char>(b[j]))) {
        nb = nb * 10 + (b[j++] - '0');
      }
      if (na != nb) return na < nb ? -1 : 1;
    } else {
      char ca = static_cast<char>(std::tolower(static_cast<unsigned char>(a[i++])));
      char cb = static_cast<char>(std::tolower(static_cast<unsigned char>(b[j++])));
      if (ca != cb) return ca < cb ? -1 : 1;
    }
  }
  if (i == a.size() && j == b.size()) return 0;
  return i == a.size() ? -1 : 1;
}

struct EpubParseResult {
  std::string title;
  std::string author;
  std::string synopsis;
  std::vector<uint8_t> coverBytes;
  int estimatedPages = 1;
  int chapterCount = 1;
  int64_t charCount = 0;
  int64_t wordCount = 0;
  std::vector<std::string> imageEntries;
  std::vector<TextChapterSource> chapters;
  std::vector<BookPage> pages;
};

EpubParseResult parseEpub(const std::string& filePath, bool includePages, const std::string& bookId = "") {
  EpubParseResult res;
  res.title = cleanBookTitle(filePath);
  res.author = "Không rõ tác giả";
  res.synopsis = "Tệp sách EPUB tại " + filePath;

  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, filePath.c_str(), 0)) {
    return res;
  }

  mz_uint numFiles = mz_zip_reader_get_num_files(&zip);
  std::vector<std::string> entryNames(numFiles);
  std::unordered_map<std::string, mz_uint> lowerMap;
  std::unordered_map<std::string, mz_uint> baseNameMap;
  for (mz_uint i = 0; i < numFiles; ++i) {
    char fname[512];
    mz_zip_reader_get_filename(&zip, i, fname, sizeof(fname));
    entryNames[i] = fname;
    std::string k1 = normalizeZipKey(fname);
    std::string k2 = normalizeZipKey(urlDecode(fname));
    if (!k1.empty() && lowerMap.find(k1) == lowerMap.end()) lowerMap[k1] = i;
    if (!k2.empty() && lowerMap.find(k2) == lowerMap.end()) lowerMap[k2] = i;
    if (k1.rfind("__macosx/", 0) != 0) {
      std::string bn = toLowerAscii(fs::path(k2).filename().string());
      if (!bn.empty() && bn.rfind("._", 0) != 0 && baseNameMap.find(bn) == baseNameMap.end()) {
        baseNameMap[bn] = i;
      }
    }
  }

  auto extractByIndex = [&](mz_uint idx, std::vector<uint8_t>& outBytes) -> bool {
    size_t sz = 0;
    void* ptr = mz_zip_reader_extract_to_heap(&zip, idx, &sz, 0);
    if (!ptr) return false;
    outBytes.assign(static_cast<const uint8_t*>(ptr), static_cast<const uint8_t*>(ptr) + sz);
    mz_free(ptr);
    return !outBytes.empty();
  };

  auto locateEntryIndex = [&](const std::string& path, bool allowBaseFallback = false) -> int {
    std::string k1 = normalizeZipKey(path);
    auto it = lowerMap.find(k1);
    if (it != lowerMap.end()) return static_cast<int>(it->second);
    std::string k2 = normalizeZipKey(urlDecode(path));
    it = lowerMap.find(k2);
    if (it != lowerMap.end()) return static_cast<int>(it->second);
    if (allowBaseFallback) {
      std::string bn = toLowerAscii(fs::path(k2).filename().string());
      auto bit = baseNameMap.find(bn);
      if (bit != baseNameMap.end()) return static_cast<int>(bit->second);
    }
    return -1;
  };

  auto findEntry = [&](const std::string& path, std::string& outStr) -> bool {
    int idx = locateEntryIndex(path, false);
    if (idx < 0) return false;
    size_t sz = 0;
    void* ptr = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(idx), &sz, 0);
    if (!ptr) return false;
    outStr.assign(static_cast<const char*>(ptr), sz);
    mz_free(ptr);
    return true;
  };

  auto findEntryBytes = [&](const std::string& path, std::vector<uint8_t>& outBytes, bool allowBase = false) -> bool {
    int idx = locateEntryIndex(path, allowBase);
    if (idx < 0) return false;
    return extractByIndex(static_cast<mz_uint>(idx), outBytes);
  };

  auto isLikelyValidImageBytes = [&](const std::vector<uint8_t>& bytes, int* outW = nullptr, int* outH = nullptr) -> bool {
    if (bytes.size() < 16) return false;
    int iw = 0, ih = 0, icomp = 0;
    if (stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &iw, &ih, &icomp) &&
        iw > 0 && ih > 0) {
      if (outW) *outW = iw;
      if (outH) *outH = ih;
      return true;
    }
    if (bytes.size() >= 12 &&
        std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
        std::memcmp(bytes.data() + 8, "WEBP", 4) == 0) {
      if (outW) *outW = 0;
      if (outH) *outH = 0;
      return true;
    }
    return false;
  };

  auto isPureSvgBytes = [&](const std::vector<uint8_t>& bytes) -> bool {
    if (bytes.size() < 16) return false;
    size_t headLen = std::min<size_t>(bytes.size(), 1024);
    std::string head(reinterpret_cast<const char*>(bytes.data()), headLen);
    return toLowerAscii(head).find("<svg") != std::string::npos;
  };

  auto extractFirstImageRefFromMarkup = [&](const std::string& markup) -> std::string {
    std::string low = toLowerAscii(markup);
    size_t pos = 0;
    while ((pos = low.find('<', pos)) != std::string::npos) {
      if (pos + 1 >= low.size()) break;
      if (low[pos + 1] == '/' || low[pos + 1] == '!' || low[pos + 1] == '?') {
        pos += 2;
        continue;
      }
      size_t gt = markup.find('>', pos + 1);
      if (gt == std::string::npos) break;
      size_t nameEnd = pos + 1;
      while (nameEnd < gt && !std::isspace(static_cast<unsigned char>(low[nameEnd])) &&
             low[nameEnd] != '/') {
        ++nameEnd;
      }
      std::string tag = low.substr(pos + 1, nameEnd - (pos + 1));
      size_t colon = tag.find(':');
      if (colon != std::string::npos) tag = tag.substr(colon + 1);
      std::string attrs = (nameEnd < gt) ? markup.substr(nameEnd, gt - nameEnd) : std::string();
      if (tag == "img") {
        std::string src = getAttrValue(attrs, "src");
        if (src.empty()) src = getAttrValue(attrs, "data-src");
        if (!src.empty()) return src;
      } else if (tag == "image") {
        std::string href = getAttrValue(attrs, "xlink:href");
        if (href.empty()) href = getAttrValue(attrs, "href");
        if (!href.empty()) return href;
      }
      pos = gt + 1;
    }
    return {};
  };

  std::function<bool(const std::string&, int&, int&, int&, bool&, int)> resolveImageEntry =
      [&](const std::string& resolvedPath, int& outZipIdx, int& outW, int& outH, bool& outIsSvg, int depth) -> bool {
    if (resolvedPath.empty() || depth > 2) return false;
    int idx = locateEntryIndex(resolvedPath, true);
    if (idx < 0) return false;
    std::vector<uint8_t> raw;
    if (!extractByIndex(static_cast<mz_uint>(idx), raw)) return false;

    int iw = 0, ih = 0;
    if (isLikelyValidImageBytes(raw, &iw, &ih)) {
      outZipIdx = idx;
      outW = iw;
      outH = ih;
      outIsSvg = false;
      return true;
    }

    std::string ext = toLowerAscii(fs::path(entryNames[idx]).extension().string());
    if (depth < 2 && (ext == ".svg" || ext == ".xhtml" || ext == ".html" || ext == ".htm" || ext == ".xml")) {
      std::string markup(reinterpret_cast<const char*>(raw.data()), raw.size());
      std::string innerHref = extractFirstImageRefFromMarkup(markup);
      if (!innerHref.empty()) {
        std::string docDir = fs::path(entryNames[idx]).parent_path().generic_string();
        std::string nextTarget = resolveZipPosixPath(docDir, innerHref);
        if (resolveImageEntry(nextTarget, outZipIdx, outW, outH, outIsSvg, depth + 1)) {
          return true;
        }
      }
      if (ext == ".svg" && isPureSvgBytes(raw)) {
        outZipIdx = idx;
        outW = 0;
        outH = 0;
        outIsSvg = true;
        return true;
      }
    }
    return false;
  };

  std::function<bool(const std::string&, std::vector<uint8_t>&, int)> tryExtractCoverImage =
      [&](const std::string& resolvedPath, std::vector<uint8_t>& outBytes, int depth) -> bool {
    if (resolvedPath.empty() || depth > 2) return false;
    std::vector<uint8_t> raw;
    if (!findEntryBytes(resolvedPath, raw, depth == 0)) return false;
    if (isLikelyValidImageBytes(raw)) {
      outBytes = std::move(raw);
      return true;
    }
    std::string ext = toLowerAscii(fs::path(resolvedPath).extension().string());
    if (depth < 2 && (ext == ".xhtml" || ext == ".html" || ext == ".htm" || ext == ".svg" || ext == ".xml")) {
      std::string markup(reinterpret_cast<const char*>(raw.data()), raw.size());
      std::string imgHref = extractFirstImageRefFromMarkup(markup);
      if (!imgHref.empty()) {
        std::string htmlDir = fs::path(resolvedPath).parent_path().generic_string();
        std::string nextTarget = resolveZipPosixPath(htmlDir, imgHref);
        if (tryExtractCoverImage(nextTarget, outBytes, depth + 1)) {
          return true;
        }
      }
      if (ext == ".svg" && isPureSvgBytes(raw)) {
        outBytes = std::move(raw);
        return true;
      }
    }
    return false;
  };

  std::string opfPath;
  std::string containerXml;
  if (findEntry("META-INF/container.xml", containerXml)) {
    opfPath = getAttrValue(containerXml, "full-path");
  }
  if (opfPath.empty()) {
    for (const auto& name : entryNames) {
      if (endsWithCI(name, ".opf")) {
        opfPath = name;
        break;
      }
    }
  }

  std::vector<std::string> spineHrefs;
  if (!opfPath.empty()) {
    std::string opfXml;
    if (findEntry(opfPath, opfXml)) {
      std::string opfDir = fs::path(opfPath).parent_path().generic_string();
      std::string t = extractXmlTagText(opfXml, "dc:title");
      if (t.empty()) t = extractXmlTagText(opfXml, "title");
      if (!t.empty()) res.title = t;
      std::string a = extractXmlTagText(opfXml, "dc:creator");
      if (a.empty()) a = extractXmlTagText(opfXml, "creator");
      if (!a.empty()) res.author = a;
      std::string d = extractXmlTagText(opfXml, "dc:description");
      if (d.empty()) d = extractXmlTagText(opfXml, "description");
      if (!d.empty()) res.synopsis = truncateUtf8Bytes(d, 360);

      struct ManifestItem {
        std::string id;
        std::string href;
        std::string properties;
        std::string mediaType;
      };
      std::vector<ManifestItem> manifestList;
      std::unordered_map<std::string, size_t> manifestById;
      std::unordered_map<std::string, size_t> manifestByIdLow;
      std::vector<std::string> metaCoverContents;
      std::vector<std::string> metaCoverProps;
      std::vector<std::string> guideCoverHrefs;

      std::string opfLow = toLowerAscii(opfXml);
      size_t pos = 0;
      while ((pos = opfLow.find('<', pos)) != std::string::npos) {
        if (pos + 1 >= opfLow.size()) break;
        if (opfLow[pos + 1] == '/' || opfLow[pos + 1] == '!' || opfLow[pos + 1] == '?') {
          pos += 2;
          continue;
        }
        size_t gt = opfXml.find('>', pos + 1);
        if (gt == std::string::npos) break;
        size_t nameEnd = pos + 1;
        while (nameEnd < gt && !std::isspace(static_cast<unsigned char>(opfLow[nameEnd])) &&
               opfLow[nameEnd] != '/') {
          ++nameEnd;
        }
        std::string tag = opfLow.substr(pos + 1, nameEnd - (pos + 1));
        size_t colon = tag.find(':');
        if (colon != std::string::npos) tag = tag.substr(colon + 1);
        std::string attrs = (nameEnd < gt) ? opfXml.substr(nameEnd, gt - nameEnd) : std::string();

        if (tag == "item") {
          std::string id = getAttrValue(attrs, "id");
          std::string href = getAttrValue(attrs, "href");
          if (!href.empty()) {
            size_t mIdx = manifestList.size();
            manifestList.push_back({id, href, getAttrValue(attrs, "properties"), getAttrValue(attrs, "media-type")});
            if (!id.empty()) {
              manifestById[id] = mIdx;
              manifestByIdLow[toLowerAscii(id)] = mIdx;
            }
          }
        } else if (tag == "meta") {
          std::string mName = toLowerAscii(getAttrValue(attrs, "name"));
          std::string mProp = toLowerAscii(getAttrValue(attrs, "property"));
          if (mName == "cover") {
            std::string cid = getAttrValue(attrs, "content");
            if (!cid.empty()) metaCoverContents.push_back(cid);
          } else if (mProp.find("cover-image") != std::string::npos) {
            std::string cid = getAttrValue(attrs, "content");
            if (!cid.empty()) metaCoverProps.push_back(cid);
            if (gt > pos && opfXml[gt - 1] != '/') {
              size_t closeMeta = opfLow.find("</", gt + 1);
              if (closeMeta != std::string::npos && closeMeta - gt < 260) {
                std::string inner = collapseWhitespace(decodeHtmlEntities(opfXml.substr(gt + 1, closeMeta - (gt + 1))));
                if (!inner.empty()) metaCoverProps.push_back(inner);
              }
            }
          }
        } else if (tag == "reference") {
          std::string rType = toLowerAscii(getAttrValue(attrs, "type"));
          std::string rHref = getAttrValue(attrs, "href");
          if (!rHref.empty() &&
              (rType.find("cover") != std::string::npos || rType == "title-page")) {
            guideCoverHrefs.push_back(rHref);
          }
        } else if (tag == "itemref") {
          std::string idref = getAttrValue(attrs, "idref");
          if (!idref.empty()) {
            auto itExact = manifestById.find(idref);
            auto itLow = manifestByIdLow.find(toLowerAscii(idref));
            size_t foundIdx = (itExact != manifestById.end()) ? itExact->second
                              : (itLow != manifestByIdLow.end() ? itLow->second : SIZE_MAX);
            if (foundIdx != SIZE_MAX) {
              spineHrefs.push_back(resolveZipPosixPath(opfDir, manifestList[foundIdx].href));
            }
          }
        }
        pos = gt + 1;
      }

      // Tier 4a: EPUB 3 properties="cover-image"
      if (res.coverBytes.empty()) {
        for (const auto& item : manifestList) {
          if (toLowerAscii(item.properties).find("cover-image") != std::string::npos) {
            if (tryExtractCoverImage(resolveZipPosixPath(opfDir, item.href), res.coverBytes, 0)) {
              break;
            }
          }
        }
      }

      // Tier 4b: EPUB 2 <meta name="cover" content="...">
      if (res.coverBytes.empty()) {
        for (const auto& cid : metaCoverContents) {
          std::string targetHref;
          auto it = manifestById.find(cid);
          if (it != manifestById.end()) {
            targetHref = manifestList[it->second].href;
          } else {
            auto itLow = manifestByIdLow.find(toLowerAscii(cid));
            if (itLow != manifestByIdLow.end()) {
              targetHref = manifestList[itLow->second].href;
            }
          }
          if (!targetHref.empty() &&
              tryExtractCoverImage(resolveZipPosixPath(opfDir, targetHref), res.coverBytes, 0)) {
            break;
          }
          // Fallback: sometimes content="..." is directly a filename or relative href
          if (tryExtractCoverImage(resolveZipPosixPath(opfDir, cid), res.coverBytes, 0)) {
            break;
          }
        }
      }

      // Tier 4c: <meta property="cover-image">path</meta>
      if (res.coverBytes.empty()) {
        for (const auto& ch : metaCoverProps) {
          std::string targetHref = ch;
          auto it = manifestByIdLow.find(toLowerAscii(ch));
          if (it != manifestByIdLow.end()) targetHref = manifestList[it->second].href;
          if (tryExtractCoverImage(resolveZipPosixPath(opfDir, targetHref), res.coverBytes, 0)) {
            break;
          }
        }
      }

      // Tier 4d: <guide><reference type="cover" href="..."/></guide>
      if (res.coverBytes.empty()) {
        for (const auto& gh : guideCoverHrefs) {
          if (tryExtractCoverImage(resolveZipPosixPath(opfDir, gh), res.coverBytes, 0)) {
            break;
          }
        }
      }

      // Tier 4e: Manifest item with "cover" or "bia" in id/href (images first, then XHTML/SVG)
      if (res.coverBytes.empty()) {
        for (int pass = 0; pass < 2 && res.coverBytes.empty(); ++pass) {
          for (const auto& item : manifestList) {
            bool isImgMime = (toLowerAscii(item.mediaType).rfind("image/", 0) == 0);
            if ((pass == 0) != isImgMime) continue;
            std::string idNorm = normalizeVi(item.id);
            std::string hrefNorm = normalizeVi(item.href);
            if (idNorm.find("cover") != std::string::npos ||
                hrefNorm.find("cover") != std::string::npos ||
                idNorm.find("bia") != std::string::npos ||
                hrefNorm.find("bia") != std::string::npos) {
              if (tryExtractCoverImage(resolveZipPosixPath(opfDir, item.href), res.coverBytes, 0)) {
                break;
              }
            }
          }
        }
      }
    }
  }

  if (spineHrefs.empty()) {
    for (const auto& name : entryNames) {
      if (name.rfind("__MACOSX", 0) != 0 &&
          (endsWithCI(name, ".xhtml") || endsWithCI(name, ".html") || endsWithCI(name, ".htm"))) {
        spineHrefs.push_back(name);
      }
    }
    std::sort(spineHrefs.begin(), spineHrefs.end(), [](const std::string& a, const std::string& b) {
      return naturalCompare(a, b) < 0;
    });
  }

  // Tier 5 fallback: first image inside first few spine pages, or first image archive entry
  if (res.coverBytes.empty()) {
    size_t probePages = std::min<size_t>(spineHrefs.size(), 4);
    for (size_t i = 0; i < probePages; ++i) {
      if (tryExtractCoverImage(spineHrefs[i], res.coverBytes, 0)) {
        break;
      }
    }
  }
  if (res.coverBytes.empty()) {
    std::vector<std::string> archiveImgs;
    for (const auto& name : entryNames) {
      std::string k = normalizeZipKey(name);
      if (k.rfind("__macosx/", 0) == 0) continue;
      std::string base = fs::path(k).filename().string();
      if (base.rfind("._", 0) == 0) continue;
      std::string ext = toLowerAscii(fs::path(k).extension().string());
      if (isImageExt(ext)) archiveImgs.push_back(name);
    }
    std::sort(archiveImgs.begin(), archiveImgs.end(), [](const std::string& a, const std::string& b) {
      auto score = [](const std::string& p) {
        std::string n = normalizeVi(p);
        if (n.find("cover") != std::string::npos || n.find("bia") != std::string::npos) return 0;
        return 1;
      };
      int sa = score(a), sb = score(b);
      if (sa != sb) return sa < sb;
      return naturalCompare(a, b) < 0;
    });
    for (const auto& imgPath : archiveImgs) {
      if (tryExtractCoverImage(imgPath, res.coverBytes, 0)) break;
    }
  }

  res.estimatedPages = std::max(1, static_cast<int>(spineHrefs.size()));
  res.chapterCount = std::max(1, static_cast<int>(spineHrefs.size()));

  if (includePages) {
    std::set<std::string> uniqueChaps;
    std::unordered_map<int, int> zipIdxToSlot;

    auto internImageSlot = [&](const std::string& baseDir, const std::string& rawHref, bool spineHasText) -> std::string {
      int zIdx = -1, iw = 0, ih = 0;
      bool isSvg = false;
      std::string resolved = resolveZipPosixPath(baseDir, rawHref);
      if (!resolveImageEntry(resolved, zIdx, iw, ih, isSvg, 0) || zIdx < 0) {
        return {};
      }
      if (!isSvg && iw > 0 && ih > 0) {
        if (iw <= 8 || ih <= 8) return {};
        if (spineHasText && iw < 48 && ih < 48) return {};
        if (!spineHasText && (iw < 16 || ih < 16)) return {};
      }
      int slot = -1;
      auto zit = zipIdxToSlot.find(zIdx);
      if (zit != zipIdxToSlot.end()) {
        slot = zit->second;
      } else {
        slot = static_cast<int>(res.imageEntries.size());
        res.imageEntries.push_back(entryNames[static_cast<size_t>(zIdx)]);
        zipIdxToSlot[zIdx] = slot;
      }
      return "epub:" + bookId + ":" + std::to_string(slot);
    };

    for (size_t i = 0; i < spineHrefs.size(); ++i) {
      const std::string& spinePath = spineHrefs[i];
      std::string spExt = toLowerAscii(fs::path(spinePath).extension().string());

      // EPUB 3 direct image or SVG spine entry
      if (isImageExt(spExt) || spExt == ".svg") {
        std::string imgKey = internImageSlot("", spinePath, false);
        if (!imgKey.empty()) {
          std::string chapTitle = "Trang " + std::to_string(i + 1);
          uniqueChaps.insert(chapTitle);
          TextChapterSource chap;
          chap.chapterTitle = chapTitle;
          chap.blocks.push_back({true, "", imgKey});
          auto chunked = paginateTextBlocks(chapTitle, "", chap.blocks);
          res.chapters.push_back(std::move(chap));
          res.pages.insert(res.pages.end(),
                           std::make_move_iterator(chunked.begin()),
                           std::make_move_iterator(chunked.end()));
        }
        continue;
      }

      std::string html;
      if (!findEntry(spinePath, html)) continue;
      std::string heading;
      std::vector<HtmlRawBlock> rawBlocks;
      extractHtmlBlocks(html, heading, rawBlocks);
      std::string docDir = fs::path(spinePath).parent_path().generic_string();

      bool spineHasText = !heading.empty();
      if (!spineHasText) {
        for (const auto& rb : rawBlocks) {
          if (!rb.isImage && !rb.text.empty()) {
            spineHasText = true;
            break;
          }
        }
      }

      std::string chapTitle = heading.empty() ? ("Phần " + std::to_string(i + 1)) : heading;
      TextChapterSource chap;
      chap.chapterTitle = chapTitle;
      chap.heading = heading;

      for (const auto& rb : rawBlocks) {
        if (rb.isImage) {
          std::string imgKey = internImageSlot(docDir, rb.rawHref, spineHasText);
          if (!imgKey.empty()) {
            TextContentBlock blk;
            blk.isImage = true;
            blk.imageKey = std::move(imgKey);
            chap.blocks.push_back(std::move(blk));
          }
        } else if (!rb.text.empty()) {
          res.charCount += static_cast<int64_t>(utf8CharLength(rb.text));
          std::istringstream wiss(rb.text);
          std::string w;
          while (wiss >> w) res.wordCount++;

          chap.paragraphs.push_back(rb.text);
          TextContentBlock blk;
          blk.isImage = false;
          blk.text = rb.text;
          chap.blocks.push_back(std::move(blk));
        }
      }

      if (!chap.blocks.empty() || !heading.empty()) {
        uniqueChaps.insert(chapTitle);
        auto chunked = paginateTextBlocks(chapTitle, heading, chap.blocks);
        res.chapters.push_back(std::move(chap));
        res.pages.insert(res.pages.end(),
                         std::make_move_iterator(chunked.begin()),
                         std::make_move_iterator(chunked.end()));
      }
    }
    if (res.chapters.empty()) {
      TextChapterSource fallbackChap;
      fallbackChap.chapterTitle = res.title;
      fallbackChap.paragraphs = {"Không tìm thấy nội dung văn bản trong tệp EPUB này."};
      fallbackChap.blocks.push_back({false, fallbackChap.paragraphs[0], ""});
      res.chapters.push_back(std::move(fallbackChap));
    }
    if (res.pages.empty()) {
      BookPage fallback;
      fallback.chapter = res.title;
      fallback.paragraphs = {"Không tìm thấy nội dung văn bản trong tệp EPUB này."};
      res.pages.push_back(std::move(fallback));
    }
    res.chapterCount = std::max(1, static_cast<int>(uniqueChaps.size()));
  } else {
    int64_t totalChars = 0;
    int64_t totalWords = 0;
    int64_t totalImgs = 0;
    size_t sampleCount = std::min<size_t>(spineHrefs.size(), 40);
    for (size_t i = 0; i < sampleCount; ++i) {
      std::string spExt = toLowerAscii(fs::path(spineHrefs[i]).extension().string());
      if (isImageExt(spExt) || spExt == ".svg") {
        totalImgs++;
        continue;
      }
      std::string html;
      if (!findEntry(spineHrefs[i], html)) continue;
      std::string heading;
      std::vector<HtmlRawBlock> rawBlocks;
      extractHtmlBlocks(html, heading, rawBlocks);
      for (const auto& rb : rawBlocks) {
        if (rb.isImage) {
          totalImgs++;
        } else {
          totalChars += static_cast<int64_t>(utf8CharLength(rb.text));
          std::istringstream wiss(rb.text);
          std::string w;
          while (wiss >> w) totalWords++;
        }
      }
    }
    if (sampleCount > 0 && spineHrefs.size() > sampleCount) {
      double ratio = static_cast<double>(spineHrefs.size()) / static_cast<double>(sampleCount);
      totalChars = static_cast<int64_t>(totalChars * ratio);
      totalWords = static_cast<int64_t>(totalWords * ratio);
      totalImgs = static_cast<int64_t>(totalImgs * ratio);
    }
    res.charCount = totalChars;
    res.wordCount = totalWords;
    int estTextPages = (totalChars > 0) ? static_cast<int>((totalChars + 560) / 1120) : 0;
    res.estimatedPages = std::max(1, estTextPages + static_cast<int>(totalImgs));
  }

  mz_zip_reader_end(&zip);
  return res;
}

std::vector<std::string> listCbzEntries(const std::string& filePath) {
  std::vector<std::string> entries;
  mz_zip_archive zip{};
  if (!mz_zip_reader_init_file(&zip, filePath.c_str(), 0)) return entries;
  mz_uint numFiles = mz_zip_reader_get_num_files(&zip);
  for (mz_uint i = 0; i < numFiles; ++i) {
    if (mz_zip_reader_is_file_a_directory(&zip, i)) continue;
    char fname[512];
    mz_zip_reader_get_filename(&zip, i, fname, sizeof(fname));
    std::string name(fname);
    if (name.rfind("__MACOSX/", 0) == 0) continue;
    std::string base = fs::path(name).filename().string();
    if (base.rfind("._", 0) == 0) continue;
    std::string ext = toLowerAscii(fs::path(name).extension().string());
    if (isImageExt(ext)) entries.push_back(std::move(name));
  }
  mz_zip_reader_end(&zip);
  std::sort(entries.begin(), entries.end(), [](const std::string& a, const std::string& b) {
    return naturalCompare(a, b) < 0;
  });
  return entries;
}

std::string findSidecarCover(const fs::path& bookPath) {
  fs::path dir = bookPath.parent_path();
  std::string stemLow = toLowerAscii(bookPath.stem().string());
  int bestTier = 99;
  std::string bestPath;
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator(dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    std::string fname = entry.path().filename().string();
    if (fname.empty() || fname[0] == '.') continue;
    std::string ext = toLowerAscii(entry.path().extension().string());
    if (!isImageExt(ext)) continue;

    std::string entryStem = entry.path().stem().string();
    std::string entryStemLow = toLowerAscii(entryStem);
    int tier = 99;
    if (entryStemLow == stemLow) {
      tier = 1; // Tier 1: Same filename stem as book
    } else if (entryStemLow == "cover") {
      tier = 2; // Tier 2: cover.*
    } else if (normalizeVi(entryStem) == "bia") {
      tier = 3; // Tier 3: bìa.* / bia.*
    }
    if (tier < 99 && (tier < bestTier || (tier == bestTier && !bestPath.empty() && entry.path().string() < bestPath))) {
      bestTier = tier;
      bestPath = entry.path().string();
    }
  }
  return bestPath;
}

// Decode JPEG/PNG via stb_image or fallback via MuPDF (WebP, etc.)
bool decodeImageBufferToRGBA(fz_context* ctx,
                             const uint8_t* data,
                             size_t len,
                             int maxDim,
                             int& outW,
                             int& outH,
                             std::vector<uint8_t>& outRgba) {
  int w = 0, h = 0, ch = 0;
  unsigned char* pixels = stbi_load_from_memory(data, static_cast<int>(len), &w, &h, &ch, 4);
  if (pixels && w > 0 && h > 0) {
    if (maxDim > 0 && (w > maxDim || h > maxDim)) {
      float s = static_cast<float>(maxDim) / static_cast<float>(std::max(w, h));
      int nw = std::max(1, static_cast<int>(w * s));
      int nh = std::max(1, static_cast<int>(h * s));
      outRgba.resize(static_cast<size_t>(nw) * nh * 4);
      stbir_resize_uint8_linear(pixels, w, h, 0, outRgba.data(), nw, nh, 0, STBIR_RGBA);
      stbi_image_free(pixels);
      outW = nw;
      outH = nh;
    } else {
      outRgba.assign(pixels, pixels + static_cast<size_t>(w) * h * 4);
      stbi_image_free(pixels);
      outW = w;
      outH = h;
    }
    return true;
  }
  if (pixels) stbi_image_free(pixels);

  // Fallback to MuPDF image or pure vector SVG decoder (handles WebP, progressive variants, SVG)
  if (!ctx || !data || len == 0) return false;

  {
    size_t headLen = std::min<size_t>(len, 1024);
    std::string head(reinterpret_cast<const char*>(data), headLen);
    if (toLowerAscii(head).find("<svg") != std::string::npos) {
      fz_stream* stm = nullptr;
      fz_document* svgDoc = nullptr;
      fz_page* svgPage = nullptr;
      fz_pixmap* svgPix = nullptr;
      bool svgOk = false;
      fz_try(ctx) {
        stm = fz_open_memory(ctx, data, len);
        svgDoc = fz_open_document_with_stream(ctx, "image/svg+xml", stm);
        if (fz_count_pages(ctx, svgDoc) > 0) {
          svgPage = fz_load_page(ctx, svgDoc, 0);
          fz_rect bounds = fz_bound_page(ctx, svgPage);
          float pw = std::max(1.0f, bounds.x1 - bounds.x0);
          float ph = std::max(1.0f, bounds.y1 - bounds.y0);
          float target = (maxDim > 0) ? static_cast<float>(maxDim) : 800.0f;
          float scale = std::clamp(target / std::max(pw, ph), 0.25f, 6.0f);
          svgPix = fz_new_pixmap_from_page(ctx, svgPage, fz_scale(scale, scale), fz_device_rgb(ctx), 0);
          int sw = fz_pixmap_width(ctx, svgPix);
          int sh = fz_pixmap_height(ctx, svgPix);
          int stride = fz_pixmap_stride(ctx, svgPix);
          int comp = fz_pixmap_components(ctx, svgPix);
          const uint8_t* src = fz_pixmap_samples(ctx, svgPix);
          if (sw > 0 && sh > 0 && src && (comp == 3 || comp == 4)) {
            outRgba.resize(static_cast<size_t>(sw) * sh * 4);
            for (int y = 0; y < sh; ++y) {
              const uint8_t* row = src + y * stride;
              uint8_t* dst = &outRgba[static_cast<size_t>(y) * sw * 4];
              if (comp == 4) {
                std::memcpy(dst, row, static_cast<size_t>(sw) * 4);
              } else {
                for (int x = 0; x < sw; ++x) {
                  dst[x * 4 + 0] = row[x * 3 + 0];
                  dst[x * 4 + 1] = row[x * 3 + 1];
                  dst[x * 4 + 2] = row[x * 3 + 2];
                  dst[x * 4 + 3] = 255;
                }
              }
            }
            outW = sw;
            outH = sh;
            svgOk = true;
          }
        }
      }
      fz_always(ctx) {
        fz_drop_pixmap(ctx, svgPix);
        fz_drop_page(ctx, svgPage);
        fz_drop_document(ctx, svgDoc);
        fz_drop_stream(ctx, stm);
      }
      fz_catch(ctx) {
        svgOk = false;
      }
      if (svgOk && !outRgba.empty()) return true;
      outRgba.clear();
    }
  }

  fz_buffer* fzbuf = nullptr;
  fz_image* img = nullptr;
  fz_pixmap* pix = nullptr;
  fz_pixmap* rgbPix = nullptr;
  fz_try(ctx) {
    fzbuf = fz_new_buffer_from_shared_data(ctx, data, len);
    img = fz_new_image_from_buffer(ctx, fzbuf);
    pix = fz_get_pixmap_from_image(ctx, img, nullptr, nullptr, nullptr, nullptr);
    rgbPix = fz_convert_pixmap(ctx, pix, fz_device_rgb(ctx), nullptr, nullptr, fz_default_color_params, 1);
    int pw = fz_pixmap_width(ctx, rgbPix);
    int ph = fz_pixmap_height(ctx, rgbPix);
    int stride = fz_pixmap_stride(ctx, rgbPix);
    int comp = fz_pixmap_components(ctx, rgbPix);
    const uint8_t* src = fz_pixmap_samples(ctx, rgbPix);
    if (pw > 0 && ph > 0 && src && (comp == 3 || comp == 4)) {
      std::vector<uint8_t> tmp(static_cast<size_t>(pw) * ph * 4);
      for (int y = 0; y < ph; ++y) {
        const uint8_t* row = src + y * stride;
        uint8_t* dst = &tmp[static_cast<size_t>(y) * pw * 4];
        if (comp == 4) {
          std::memcpy(dst, row, static_cast<size_t>(pw) * 4);
        } else {
          for (int x = 0; x < pw; ++x) {
            dst[x * 4 + 0] = row[x * 3 + 0];
            dst[x * 4 + 1] = row[x * 3 + 1];
            dst[x * 4 + 2] = row[x * 3 + 2];
            dst[x * 4 + 3] = 255;
          }
        }
      }
      if (maxDim > 0 && (pw > maxDim || ph > maxDim)) {
        float s = static_cast<float>(maxDim) / static_cast<float>(std::max(pw, ph));
        int nw = std::max(1, static_cast<int>(pw * s));
        int nh = std::max(1, static_cast<int>(ph * s));
        outRgba.resize(static_cast<size_t>(nw) * nh * 4);
        stbir_resize_uint8_linear(tmp.data(), pw, ph, 0, outRgba.data(), nw, nh, 0, STBIR_RGBA);
        outW = nw;
        outH = nh;
      } else {
        outRgba = std::move(tmp);
        outW = pw;
        outH = ph;
      }
    }
  }
  fz_always(ctx) {
    fz_drop_pixmap(ctx, rgbPix);
    fz_drop_pixmap(ctx, pix);
    fz_drop_image(ctx, img);
    fz_drop_buffer(ctx, fzbuf);
  }
  fz_catch(ctx) {
    return false;
  }
  return !outRgba.empty();
}

void stbiWriteCallback(void* context, void* data, int size) {
  auto* ofs = static_cast<std::ofstream*>(context);
  ofs->write(static_cast<const char*>(data), size);
}

void saveRgbaAsJpegThumb(const std::string& path, int w, int h, const uint8_t* rgba) {
  std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
  if (!ofs) return;
  stbi_write_jpg_to_func(&stbiWriteCallback, &ofs, w, h, 4, rgba, 84);
}

void rgbToHsl(float r, float g, float b, float& outH, float& outS, float& outL) {
  float mx = std::max({r, g, b});
  float mn = std::min({r, g, b});
  outL = 0.5f * (mx + mn);
  float d = mx - mn;
  if (d < 1e-5f) {
    outH = 0.0f;
    outS = 0.0f;
    return;
  }
  outS = (outL > 0.5f) ? d / (2.0f - mx - mn) : d / (mx + mn);
  if (mx == r) outH = (g - b) / d + (g < b ? 6.0f : 0.0f);
  else if (mx == g) outH = (b - r) / d + 2.0f;
  else outH = (r - g) / d + 4.0f;
  outH /= 6.0f;
}

float hueToRgb(float p, float q, float t) {
  if (t < 0.0f) t += 1.0f;
  if (t > 1.0f) t -= 1.0f;
  if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
  if (t < 0.5f) return q;
  if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
  return p;
}

void hslToRgb(float h, float s, float l, float& r, float& g, float& b) {
  if (s < 1e-4f) {
    r = g = b = l;
    return;
  }
  float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
  float p = 2.0f * l - q;
  r = hueToRgb(p, q, h + 1.0f / 3.0f);
  g = hueToRgb(p, q, h);
  b = hueToRgb(p, q, h - 1.0f / 3.0f);
}

ColorRGBA computeCoverAmbientColor(const uint8_t* rgba, int w, int h) {
  if (!rgba || w <= 0 || h <= 0) return {56, 189, 248, 86};
  constexpr int kBins = 24;
  double binWeight[kBins] = {};
  double binR[kBins] = {};
  double binG[kBins] = {};
  double binB[kBins] = {};
  double sumAllR = 0.0, sumAllG = 0.0, sumAllB = 0.0, sumAllW = 0.0;
  double totalChromaticW = 0.0;

  int marginX = std::max(0, w / 18);
  int marginY = std::max(0, h / 18);
  int x0 = marginX, x1 = std::max(x0 + 1, w - marginX);
  int y0 = marginY, y1 = std::max(y0 + 1, h - marginY);
  int stepX = std::max(1, (x1 - x0) / 36);
  int stepY = std::max(1, (y1 - y0) / 36);

  for (int y = y0; y < y1; y += stepY) {
    for (int x = x0; x < x1; x += stepX) {
      size_t idx = (static_cast<size_t>(y) * w + x) * 4;
      uint8_t a = rgba[idx + 3];
      if (a < 128) continue;
      float r = rgba[idx + 0] / 255.0f;
      float g = rgba[idx + 1] / 255.0f;
      float b = rgba[idx + 2] / 255.0f;
      float hh = 0.0f, ss = 0.0f, ll = 0.0f;
      rgbToHsl(r, g, b, hh, ss, ll);

      double baseW = (ll > 0.05f && ll < 0.94f) ? 1.0 : 0.2;
      sumAllR += r * baseW;
      sumAllG += g * baseW;
      sumAllB += b * baseW;
      sumAllW += baseW;

      if (ss > 0.14f && ll > 0.08f && ll < 0.90f) {
        double wPix = (0.30 + ss * 1.9) * std::max(0.25, 1.0 - std::fabs(ll - 0.50) * 0.95);
        int bin = static_cast<int>(std::floor(hh * kBins)) % kBins;
        if (bin < 0) bin += kBins;
        binWeight[bin] += wPix;
        binR[bin] += r * wPix;
        binG[bin] += g * wPix;
        binB[bin] += b * wPix;
        totalChromaticW += wPix;
      }
    }
  }

  double outR = 0.22, outG = 0.65, outB = 0.92;
  if (totalChromaticW > sumAllW * 0.04) {
    int bestBin = 0;
    double bestScore = -1.0;
    for (int i = 0; i < kBins; ++i) {
      double smoothScore = binWeight[i] +
                           0.45 * binWeight[(i + kBins - 1) % kBins] +
                           0.45 * binWeight[(i + 1) % kBins];
      if (smoothScore > bestScore) {
        bestScore = smoothScore;
        bestBin = i;
      }
    }
    int bPrev = (bestBin + kBins - 1) % kBins;
    int bNext = (bestBin + 1) % kBins;
    double wSum = binWeight[bestBin] + 0.5 * binWeight[bPrev] + 0.5 * binWeight[bNext];
    if (wSum > 1e-6) {
      outR = (binR[bestBin] + 0.5 * binR[bPrev] + 0.5 * binR[bNext]) / wSum;
      outG = (binG[bestBin] + 0.5 * binG[bPrev] + 0.5 * binG[bNext]) / wSum;
      outB = (binB[bestBin] + 0.5 * binB[bPrev] + 0.5 * binB[bNext]) / wSum;
    }
  } else if (sumAllW > 1e-6) {
    outR = sumAllR / sumAllW;
    outG = sumAllG / sumAllW;
    outB = sumAllB / sumAllW;
  }

  float fh = 0.0f, fs = 0.0f, fl = 0.0f;
  rgbToHsl(static_cast<float>(outR), static_cast<float>(outG), static_cast<float>(outB), fh, fs, fl);
  if (fs > 0.08f) {
    fs = std::clamp(fs * 1.12f, 0.18f, 0.86f);
  }
  fl = std::clamp(fl, 0.48f, 0.72f);
  float nr = 0.0f, ng = 0.0f, nb = 0.0f;
  hslToRgb(fh, fs, fl, nr, ng, nb);

  return {
    static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(nr * 255.0f)), 0, 255)),
    static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(ng * 255.0f)), 0, 255)),
    static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(nb * 255.0f)), 0, 255)),
    86
  };
}

bool computePageEdgeProfileRect(const uint8_t* rgba,
                                int w,
                                int h,
                                int bx0,
                                int by0,
                                int bx1,
                                int by1,
                                PageEdgeProfile& outProf) {
  outProf = PageEdgeProfile{};
  if (!rgba || w <= 4 || h <= 4) return false;
  bx0 = std::clamp(bx0, 0, w - 4);
  by0 = std::clamp(by0, 0, h - 4);
  bx1 = std::clamp(bx1, bx0 + 4, w);
  by1 = std::clamp(by1, by0 + 4, h);
  int rw = bx1 - bx0;
  int rh = by1 - by0;

  constexpr int N = PageEdgeProfile::kSegs;
  const int bandX = std::clamp(static_cast<int>(std::round(rw * 0.025f)), 3, 18);
  const int bandY = std::clamp(static_cast<int>(std::round(rh * 0.025f)), 3, 18);
  const int inset = (rw >= 48 && rh >= 48) ? 2 : 0;

  auto sampleBoxAvg = [&](int x0, int y0, int x1, int y1, ColorRGBA& dst) -> bool {
    x0 = std::clamp(x0, bx0, bx1 - 1);
    y0 = std::clamp(y0, by0, by1 - 1);
    x1 = std::clamp(x1, x0 + 1, bx1);
    y1 = std::clamp(y1, y0 + 1, by1);
    int sx = std::max(1, (x1 - x0) / 10);
    int sy = std::max(1, (y1 - y0) / 6);
    double sr = 0.0, sg = 0.0, sb = 0.0;
    uint64_t cnt = 0;
    for (int y = y0; y < y1; y += sy) {
      const size_t row = static_cast<size_t>(y) * w * 4;
      for (int x = x0; x < x1; x += sx) {
        size_t i = row + static_cast<size_t>(x) * 4;
        if (rgba[i + 3] >= 128) {
          sr += rgba[i + 0];
          sg += rgba[i + 1];
          sb += rgba[i + 2];
          ++cnt;
        }
      }
    }
    if (cnt == 0) return false;
    dst = {
      static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(sr / cnt)), 0, 255)),
      static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(sg / cnt)), 0, 255)),
      static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(sb / cnt)), 0, 255)),
      255
    };
    return true;
  };

  double avgR = 0.0, avgG = 0.0, avgB = 0.0;
  int avgCnt = 0;

  for (int s = 0; s < N; ++s) {
    int x0 = bx0 + (s * rw) / N;
    int x1 = bx0 + ((s + 1) * rw) / N;
    int y0 = by0 + (s * rh) / N;
    int y1 = by0 + ((s + 1) * rh) / N;

    if (sampleBoxAvg(x0, by0 + inset, x1, by0 + bandY, outProf.top[s])) {
      avgR += outProf.top[s].r;
      avgG += outProf.top[s].g;
      avgB += outProf.top[s].b;
      ++avgCnt;
    }
    if (sampleBoxAvg(x0, by1 - bandY, x1, by1 - inset, outProf.bottom[s])) {
      avgR += outProf.bottom[s].r;
      avgG += outProf.bottom[s].g;
      avgB += outProf.bottom[s].b;
      ++avgCnt;
    }
    if (sampleBoxAvg(bx0 + inset, y0, bx0 + bandX, y1, outProf.left[s])) {
      avgR += outProf.left[s].r;
      avgG += outProf.left[s].g;
      avgB += outProf.left[s].b;
      ++avgCnt;
    }
    if (sampleBoxAvg(bx1 - bandX, y0, bx1 - inset, y1, outProf.right[s])) {
      avgR += outProf.right[s].r;
      avgG += outProf.right[s].g;
      avgB += outProf.right[s].b;
      ++avgCnt;
    }
  }

  if (avgCnt == 0) return false;
  outProf.avg = {
    static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(avgR / avgCnt)), 0, 255)),
    static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(avgG / avgCnt)), 0, 255)),
    static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(avgB / avgCnt)), 0, 255)),
    255
  };
  outProf.valid = true;
  return true;
}

bool computePageEdgeProfile(const uint8_t* rgba, int w, int h, PageEdgeProfile& outProf) {
  return computePageEdgeProfileRect(rgba, w, h, 0, 0, w, h, outProf);
}

bool computePageAutoCropBox(const uint8_t* rgba, int w, int h, PageCropBox& outBox) {
  outBox = PageCropBox{};
  if (!rgba || w < 48 || h < 48) return false;

  const int rimX = std::clamp(w / 90, 2, 12);
  const int rimY = std::clamp(h / 90, 2, 12);
  const int stepX = std::max(1, w / 360);
  const int stepY = std::max(1, h / 460);

  struct SideModel {
    bool valid = false;
    bool transparent = false;
    int r = 255;
    int g = 255;
    int b = 255;
  };

  auto analyzeStrip = [&](bool horizontal, int fixedPos, int start, int end) -> SideModel {
    SideModel m;
    if (end <= start) return m;
    constexpr int kSamples = 28;
    int rs[kSamples]{}, gs[kSamples]{}, bs[kSamples]{};
    int opaqueCnt = 0;
    int transCnt = 0;

    for (int i = 0; i < kSamples; ++i) {
      int coord = start + (i * std::max(1, end - start - 1)) / std::max(1, kSamples - 1);
      int px = horizontal ? coord : fixedPos;
      int py = horizontal ? fixedPos : coord;
      size_t idx = (static_cast<size_t>(py) * w + px) * 4;
      if (rgba[idx + 3] < 128) {
        ++transCnt;
      } else {
        rs[opaqueCnt] = rgba[idx + 0];
        gs[opaqueCnt] = rgba[idx + 1];
        bs[opaqueCnt] = rgba[idx + 2];
        ++opaqueCnt;
      }
    }

    if (transCnt >= kSamples - 3) {
      m.valid = true;
      m.transparent = true;
      return m;
    }
    if (opaqueCnt < kSamples - 5) return m;

    std::sort(rs, rs + opaqueCnt);
    std::sort(gs, gs + opaqueCnt);
    std::sort(bs, bs + opaqueCnt);
    m.r = rs[opaqueCnt / 2];
    m.g = gs[opaqueCnt / 2];
    m.b = bs[opaqueCnt / 2];

    // Check strip uniformity (~82% of samples must be very close to median)
    int agreeCnt = 0;
    for (int i = 0; i < opaqueCnt; ++i) {
      int dr = std::abs(rs[i] - m.r);
      int dg = std::abs(gs[i] - m.g);
      int db = std::abs(bs[i] - m.b);
      if (std::max({dr, dg, db}) <= 22) ++agreeCnt;
    }
    if (agreeCnt * 100 < opaqueCnt * 80) return m;

    // Validate paper/letterbox margin signature (reject vibrant artwork like sky/grass/ocean)
    int mx = std::max({m.r, m.g, m.b});
    int mn = std::min({m.r, m.g, m.b});
    int chroma = mx - mn;
    int luma = (m.r * 3 + m.g * 6 + m.b) / 10;
    bool isLightPaper = (luma >= 168 && chroma <= 60);
    bool isDarkBorder = (mx <= 44 && chroma <= 22);
    bool isNeutralMatte = (chroma <= 18);
    if (!isLightPaper && !isDarkBorder && !isNeutralMatte) return m;

    m.valid = true;
    return m;
  };

  SideModel topM = analyzeStrip(true, rimY + 1, rimX, w - rimX);
  SideModel botM = analyzeStrip(true, h - 1 - rimY - 1, rimX, w - rimX);
  SideModel leftM = analyzeStrip(false, rimX + 1, rimY, h - rimY);
  SideModel rightM = analyzeStrip(false, w - 1 - rimX - 1, rimY, h - rimY);

  auto isFg = [&](size_t idx, const SideModel& m) -> bool {
    if (m.transparent) return rgba[idx + 3] >= 128;
    if (rgba[idx + 3] < 128) return false;
    int dr = std::abs(static_cast<int>(rgba[idx + 0]) - m.r);
    int dg = std::abs(static_cast<int>(rgba[idx + 1]) - m.g);
    int db = std::abs(static_cast<int>(rgba[idx + 2]) - m.b);
    return (dr + dg + db > 58) || (std::max({dr, dg, db}) > 26);
  };

  auto rowHasContent = [&](int y, const SideModel& m) -> bool {
    const size_t rowBase = static_cast<size_t>(y) * w * 4;
    int fgCount = 0;
    int run = 0;
    int maxRun = 0;
    for (int x = rimX; x < w - rimX; x += stepX) {
      if (isFg(rowBase + static_cast<size_t>(x) * 4, m)) {
        ++fgCount;
        ++run;
        if (run > maxRun) maxRun = run;
      } else {
        run = 0;
      }
    }
    return fgCount >= 2 && (maxRun >= 2 || fgCount >= 3);
  };

  auto colHasContent = [&](int x, const SideModel& m) -> bool {
    int fgCount = 0;
    int run = 0;
    int maxRun = 0;
    for (int y = rimY; y < h - rimY; y += stepY) {
      size_t idx = (static_cast<size_t>(y) * w + x) * 4;
      if (isFg(idx, m)) {
        ++fgCount;
        ++run;
        if (run > maxRun) maxRun = run;
      } else {
        run = 0;
      }
    }
    return fgCount >= 2 && (maxRun >= 2 || fgCount >= 3);
  };

  int topPx = 0;
  if (topM.valid) {
    topPx = rimY;
    int limit = h * 45 / 100;
    for (int y = rimY; y < limit; y += stepY) {
      if (rowHasContent(y, topM)) break;
      topPx = y;
    }
  }

  int botPx = h;
  if (botM.valid) {
    botPx = h - rimY;
    int limit = std::max(topPx + h * 30 / 100, h * 55 / 100);
    for (int y = h - 1 - rimY; y >= limit; y -= stepY) {
      if (rowHasContent(y, botM)) break;
      botPx = y + 1;
    }
  }

  int leftPx = 0;
  if (leftM.valid) {
    leftPx = rimX;
    int limit = w * 45 / 100;
    for (int x = rimX; x < limit; x += stepX) {
      if (colHasContent(x, leftM)) break;
      leftPx = x;
    }
  }

  int rightPx = w;
  if (rightM.valid) {
    rightPx = w - rimX;
    int limit = std::max(leftPx + w * 30 / 100, w * 55 / 100);
    for (int x = w - 1 - rimX; x >= limit; x -= stepX) {
      if (colHasContent(x, rightM)) break;
      rightPx = x + 1;
    }
  }

  // Add comfortable padding around trimmed content edges so text/artwork breathes
  int padX = std::clamp(static_cast<int>(std::round(w * 0.016f)), 6, 22);
  int padY = std::clamp(static_cast<int>(std::round(h * 0.016f)), 6, 22);
  if (leftPx > 0) leftPx = std::max(0, leftPx - padX);
  if (rightPx < w) rightPx = std::min(w, rightPx + padX);
  if (topPx > 0) topPx = std::max(0, topPx - padY);
  if (botPx < h) botPx = std::min(h, botPx + padY);

  float nx0 = static_cast<float>(leftPx) / static_cast<float>(w);
  float ny0 = static_cast<float>(topPx) / static_cast<float>(h);
  float nx1 = static_cast<float>(rightPx) / static_cast<float>(w);
  float ny1 = static_cast<float>(botPx) / static_cast<float>(h);

  // Reject degenerate over-crops (e.g. near-blank divider pages) or negligible (<3.2%) trims
  if ((nx1 - nx0) < 0.36f || (ny1 - ny0) < 0.36f) return false;
  if ((nx1 - nx0) > 0.968f && (ny1 - ny0) > 0.968f) return false;

  outBox.x0 = nx0;
  outBox.y0 = ny0;
  outBox.x1 = nx1;
  outBox.y1 = ny1;
  outBox.valid = true;
  return true;
}

} // namespace

BookStore::~BookStore() {
  shutdown();
}

void BookStore::init(const std::string& portDir, const std::string& booksDir) {
  std::error_code ec;
  fs::path canonPort = fs::weakly_canonical(portDir, ec);
  portDir_ = ec ? portDir : canonPort.string();
  fs::path canonBooks = fs::weakly_canonical(booksDir, ec);
  booksDir_ = ec ? booksDir : canonBooks.string();
  dataDir_ = (fs::path(portDir_) / "data").string();
  thumbsDir_ = (fs::path(portDir_) / "cache" / "thumbs").string();

  cacheFile_ = (fs::path(dataDir_) / "cache.json").string();
  settingsFile_ = (fs::path(dataDir_) / "settings.json").string();
  progressFile_ = (fs::path(dataDir_) / "progress.json").string();
  backupProgressFile_ = (fs::path(booksDir_) / ".cozyread_progress.json").string();

  fs::create_directories(dataDir_, ec);
  fs::create_directories(thumbsDir_, ec);
  fs::create_directories(booksDir_, ec);

  stopWorker_.store(false);
  workerThread_ = std::thread(&BookStore::workerLoop, this);
}

void BookStore::setWakeCallback(std::function<void()> cb) {
  std::lock_guard<std::mutex> lock(wakeMtx_);
  wakeCallback_ = std::move(cb);
}

void BookStore::shutdown() {
  {
    std::lock_guard<std::mutex> lock(wakeMtx_);
    wakeCallback_ = nullptr;
  }
  stopWorker_.store(true);
  jobCv_.notify_all();
  if (workerThread_.joinable()) {
    workerThread_.join();
  }
}

void BookStore::writeThumbFile(const std::string& bookId,
                               const uint8_t* data,
                               size_t len,
                               std::string& outPath,
                               ColorRGBA* outAmbient,
                               bool* outHasAmbient) {
  fz_context* ctx = fz_new_context(nullptr, nullptr, 32 << 20);
  int w = 0, h = 0;
  std::vector<uint8_t> rgba;
  bool ok = decodeImageBufferToRGBA(ctx, data, len, 360, w, h, rgba);
  if (ctx) fz_drop_context(ctx);
  if (!ok) return;

  if (outAmbient) {
    *outAmbient = computeCoverAmbientColor(rgba.data(), w, h);
    if (outHasAmbient) *outHasAmbient = true;
  }

  fs::path dst = fs::path(thumbsDir_) / (bookId + ".jpg");
  if (!isContainedPath(thumbsDir_, dst)) return;
  saveRgbaAsJpegThumb(dst.string(), w, h, rgba.data());
  outPath = dst.string();
}

std::vector<BookItem> BookStore::scanBooksDirectory(const std::vector<BookItem>& prevCache) {
  std::unordered_map<std::string, const BookItem*> prevByRel;
  for (const auto& b : prevCache) prevByRel[b.relPath] = &b;

  std::vector<std::string> filePaths;
  std::function<void(const fs::path&)> walk = [&](const fs::path& dir) {
    std::error_code ec;
    std::vector<fs::directory_entry> entries;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      entries.push_back(e);
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
      return compareVi(a.path().filename().string(), b.path().filename().string()) < 0;
    });
    for (const auto& entry : entries) {
      std::string name = entry.path().filename().string();
      if (name.empty() || name[0] == '.' || name == "__MACOSX") continue;
      if (!isContainedPath(booksDir_, entry.path())) continue;
      if (entry.is_directory(ec)) {
        walk(entry.path());
      } else if (entry.is_regular_file(ec)) {
        std::string ext = toLowerAscii(entry.path().extension().string());
        if (isSupportedBookExt(ext)) {
          filePaths.push_back(entry.path().string());
        }
      }
    }
  };
  walk(booksDir_);

  std::vector<BookItem> scanned;
  std::set<std::string> activeThumbs;

  for (size_t idx = 0; idx < filePaths.size(); ++idx) {
    const std::string& fullPath = filePaths[idx];
    std::error_code ec;
    std::string relPath = fs::relative(fullPath, booksDir_, ec).generic_string();
    struct stat st{};
    if (::stat(fullPath.c_str(), &st) != 0) continue;
    int64_t mtimeMs = static_cast<int64_t>(st.st_mtime) * 1000LL;
    int64_t fsize = static_cast<int64_t>(st.st_size);

    std::string ext = toLowerAscii(fs::path(fullPath).extension().string());
    BookFormat fmt = BookFormat::TXT;
    if (ext == ".epub") fmt = BookFormat::EPUB;
    else if (ext == ".cbz") fmt = BookFormat::CBZ;
    else if (ext == ".pdf") fmt = BookFormat::PDF;

    size_t slashPos = relPath.find('/');
    std::string folderName = (slashPos != std::string::npos) ? relPath.substr(0, slashPos) : "Thư mục gốc";
    std::string folderId = slugFolderId(folderName);
    std::string id = hashId(relPath);
    size_t palIdx = idx % 5;

    std::string coverPath;
    ColorRGBA sidecarAmb{56, 189, 248, 86};
    bool hasSidecarAmb = false;
    std::string sidecar = findSidecarCover(fullPath);
    if (!sidecar.empty()) {
      std::vector<uint8_t> buf;
      if (readFileBytes(sidecar, buf)) {
        writeThumbFile(id, buf.data(), buf.size(), coverPath, &sidecarAmb, &hasSidecarAmb);
      }
    }

    auto prevIt = prevByRel.find(relPath);
    const BookItem* prev = (prevIt != prevByRel.end()) ? prevIt->second : nullptr;
    bool isUnchanged = prev && prev->mtimeMs == mtimeMs && prev->fileSize == fsize;
    bool reusedThumbExists = prev && !prev->coverImagePath.empty() && fs::exists(prev->coverImagePath, ec);

    if (isUnchanged && !prev->needsPdfMeta &&
        (prev->coverImagePath.empty() || reusedThumbExists)) {
      BookItem item = *prev;
      item.id = id;
      item.folderId = folderId;
      item.folderName = folderName;
      item.filePath = fullPath;
      if (!coverPath.empty()) {
        item.coverImagePath = coverPath;
        if (hasSidecarAmb) {
          item.thumbAmbientColor = sidecarAmb;
          item.hasThumbAmbient = true;
        }
      }
      if (!item.coverImagePath.empty()) {
        activeThumbs.insert(fs::path(item.coverImagePath).filename().string());
      }
      scanned.push_back(std::move(item));
      continue;
    }

    BookItem item;
    item.id = id;
    item.relPath = relPath;
    item.mtimeMs = mtimeMs;
    item.fileSize = fsize;
    item.title = cleanBookTitle(fullPath);
    item.author = folderName;
    item.folderId = folderId;
    item.folderName = folderName;
    item.filePath = fullPath;
    item.format = fmt;
    item.coverImagePath = coverPath;
    item.thumbAmbientColor = sidecarAmb;
    item.hasThumbAmbient = hasSidecarAmb;
    item.fallbackStyle = {PALETTE_BG[palIdx], PALETTE_ACCENT[palIdx], PALETTE_MOTIF[palIdx]};
    item.ambientColor = PALETTE_AMBIENT[palIdx];
    item.synopsis = std::string("Tệp ") + formatLabel(fmt) + " trong thư mục " + folderName;

    if (fmt == BookFormat::EPUB) {
      auto epub = parseEpub(fullPath, false, id);
      if (!epub.title.empty()) item.title = epub.title;
      if (!epub.author.empty()) item.author = epub.author;
      if (!epub.synopsis.empty()) item.synopsis = epub.synopsis;
      item.totalPages = epub.estimatedPages;
      item.chapterCount = epub.chapterCount;
      item.charCount = epub.charCount;
      item.wordCount = epub.wordCount;
      if (item.coverImagePath.empty() && !epub.coverBytes.empty()) {
        writeThumbFile(id, epub.coverBytes.data(), epub.coverBytes.size(),
                       item.coverImagePath, &item.thumbAmbientColor, &item.hasThumbAmbient);
      }
    } else if (fmt == BookFormat::CBZ) {
      auto entries = listCbzEntries(fullPath);
      item.totalPages = std::max(1, static_cast<int>(entries.size()));
      std::set<std::string> cbzDirs;
      for (const auto& e : entries) {
        std::string pd = fs::path(e).parent_path().generic_string();
        if (!pd.empty() && pd != ".") cbzDirs.insert(pd);
      }
      item.chapterCount = std::max(1, static_cast<int>(cbzDirs.size()));
      item.author = "Truyện Tranh";
      item.synopsis = "Truyện tranh CBZ gồm " + std::to_string(item.totalPages) + " trang hình ảnh.";
      if (item.coverImagePath.empty() && !entries.empty()) {
        std::string cbzCoverEntry = entries[0];
        for (const auto& e : entries) {
          std::string sn = normalizeVi(fs::path(e).stem().string());
          if (sn == "cover" || sn == "bia") {
            cbzCoverEntry = e;
            break;
          }
        }
        mz_zip_archive zip{};
        if (mz_zip_reader_init_file(&zip, fullPath.c_str(), 0)) {
          int idx0 = mz_zip_reader_locate_file(&zip, cbzCoverEntry.c_str(), nullptr, 0);
          if (idx0 >= 0) {
            size_t sz = 0;
            void* ptr = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(idx0), &sz, 0);
            if (ptr) {
              writeThumbFile(id, static_cast<const uint8_t*>(ptr), sz,
                             item.coverImagePath, &item.thumbAmbientColor, &item.hasThumbAmbient);
              mz_free(ptr);
            }
          }
          mz_zip_reader_end(&zip);
        }
      }
    } else if (fmt == BookFormat::TXT) {
      std::string text = readFileString(fullPath);
      size_t chars = utf8CharLength(text);
      item.totalPages = std::max(1, static_cast<int>((chars + 1119) / 1120));
      item.charCount = static_cast<int64_t>(chars);
      std::istringstream wiss(text);
      std::string w;
      while (wiss >> w) item.wordCount++;
      item.chapterCount = 1;
      item.author = "Văn bản TXT";
      item.synopsis = collapseWhitespace(truncateUtf8Bytes(text, 320));
      if (item.synopsis.empty()) item.synopsis = "Tệp TXT trong thư mục " + folderName;
    } else if (fmt == BookFormat::PDF) {
      item.author = "Tài liệu PDF";
      item.needsPdfMeta = true;
    }

    if (!item.coverImagePath.empty()) {
      activeThumbs.insert(fs::path(item.coverImagePath).filename().string());
    }
    scanned.push_back(std::move(item));
  }

  // Cleanup orphaned thumbnails
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(thumbsDir_, ec)) {
    std::string fn = e.path().filename().string();
    if (activeThumbs.find(fn) == activeThumbs.end()) {
      fs::remove(e.path(), ec);
    }
  }

  // Persist cache.json
  json arr = json::array();
  for (const auto& b : scanned) {
    json j;
    j["id"] = b.id;
    j["relPath"] = b.relPath;
    j["mtimeMs"] = b.mtimeMs;
    j["size"] = b.fileSize;
    j["title"] = b.title;
    j["author"] = b.author;
    j["folderId"] = b.folderId;
    j["folderName"] = b.folderName;
    j["filePath"] = b.filePath;
    j["format"] = formatLabel(b.format);
    j["coverImagePath"] = b.coverImagePath;
    j["synopsis"] = b.synopsis;
    j["totalPages"] = b.totalPages;
    j["chapterCount"] = b.chapterCount;
    j["charCount"] = b.charCount;
    j["wordCount"] = b.wordCount;
    j["needsPdfMeta"] = b.needsPdfMeta;
    j["palette"] = {
      b.fallbackStyle.bg.r, b.fallbackStyle.bg.g, b.fallbackStyle.bg.b,
      b.fallbackStyle.accent.r, b.fallbackStyle.accent.g, b.fallbackStyle.accent.b,
      static_cast<int>(b.fallbackStyle.motif),
      b.ambientColor.r, b.ambientColor.g, b.ambientColor.b, b.ambientColor.a
    };
    if (b.hasThumbAmbient) {
      j["thumbAmbient"] = {
        b.thumbAmbientColor.r, b.thumbAmbientColor.g, b.thumbAmbientColor.b, b.thumbAmbientColor.a
      };
    }
    if (b.pdfMeta.hasAny()) {
      j["pdfMeta"] = {
        {"subject", b.pdfMeta.subject},
        {"keywords", b.pdfMeta.keywords},
        {"creator", b.pdfMeta.creator},
        {"producer", b.pdfMeta.producer},
        {"version", b.pdfMeta.version},
      };
    }
    if (!b.pdfChapters.empty()) {
      json chaps = json::array();
      for (const auto& c : b.pdfChapters) {
        chaps.push_back({{"title", c.title}, {"pageIdx", c.pageIdx}});
      }
      j["pdfChapters"] = chaps;
    }
    arr.push_back(std::move(j));
  }
  {
    std::lock_guard<std::mutex> lock(cacheFileMtx_);
    writeJsonAtomic(cacheFile_, {{"version", 3}, {"books", arr}});
  }

  {
    std::lock_guard<std::mutex> lock(indexMtx_);
    bookPathById_.clear();
    for (const auto& b : scanned) bookPathById_[b.id] = b.filePath;
  }
  return scanned;
}

namespace {

std::vector<BookItem> parseCachedBooks(const json& cacheJson) {
  std::vector<BookItem> out;
  if (!cacheJson.is_object()) return out;
  if (jInt(cacheJson, "version", 1) < 3) return out;
  if (!cacheJson.contains("books") || !cacheJson["books"].is_array()) return out;
  for (const auto& j : cacheJson["books"]) {
    if (!j.is_object()) continue;
    BookItem b;
    b.id = jStr(j, "id");
    b.relPath = jStr(j, "relPath");
    b.mtimeMs = jI64(j, "mtimeMs", 0);
    b.fileSize = jI64(j, "size", 0);
    b.title = jStr(j, "title");
    b.author = jStr(j, "author");
    b.folderId = jStr(j, "folderId", "root_books");
    b.folderName = jStr(j, "folderName", "Thư mục gốc");
    b.filePath = jStr(j, "filePath");
    std::string fmt = jStr(j, "format", "TXT");
    if (fmt == "EPUB") b.format = BookFormat::EPUB;
    else if (fmt == "CBZ") b.format = BookFormat::CBZ;
    else if (fmt == "PDF") b.format = BookFormat::PDF;
    else b.format = BookFormat::TXT;
    b.coverImagePath = jStr(j, "coverImagePath");
    b.synopsis = jStr(j, "synopsis");
    b.totalPages = std::max(1, jInt(j, "totalPages", 1));
    b.chapterCount = std::max(1, jInt(j, "chapterCount", 1));
    b.charCount = jI64(j, "charCount", 0);
    b.wordCount = jI64(j, "wordCount", 0);
    b.needsPdfMeta = jBool(j, "needsPdfMeta", false);
    if (j.contains("palette") && j["palette"].is_array() && j["palette"].size() >= 11) {
      const auto& p = j["palette"];
      b.fallbackStyle.bg = {
        jValU8(p[0], 0x2c), jValU8(p[1], 0x3e), jValU8(p[2], 0x35), 255
      };
      b.fallbackStyle.accent = {
        jValU8(p[3], 0xd9), jValU8(p[4], 0xa4), jValU8(p[5], 0x41), 255
      };
      int motifIdx = p[6].is_number() ? std::clamp(static_cast<int>(std::llround(p[6].get<double>())), 0, 4) : 0;
      b.fallbackStyle.motif = static_cast<FallbackMotif>(motifIdx);
      b.ambientColor = {
        jValU8(p[7], 56), jValU8(p[8], 189), jValU8(p[9], 248), jValU8(p[10], 72)
      };
    }
    if (j.contains("thumbAmbient") && j["thumbAmbient"].is_array() && j["thumbAmbient"].size() >= 4) {
      const auto& ta = j["thumbAmbient"];
      b.thumbAmbientColor = {
        jValU8(ta[0], 56), jValU8(ta[1], 189), jValU8(ta[2], 248), jValU8(ta[3], 86)
      };
      b.hasThumbAmbient = true;
    }
    if (j.contains("pdfMeta") && j["pdfMeta"].is_object()) {
      const auto& m = j["pdfMeta"];
      b.pdfMeta.subject = jStr(m, "subject");
      b.pdfMeta.keywords = jStr(m, "keywords");
      b.pdfMeta.creator = jStr(m, "creator");
      b.pdfMeta.producer = jStr(m, "producer");
      b.pdfMeta.version = jStr(m, "version");
    }
    if (j.contains("pdfChapters") && j["pdfChapters"].is_array()) {
      for (const auto& c : j["pdfChapters"]) {
        if (!c.is_object()) continue;
        std::string ct = jStr(c, "title");
        int cIdx = jInt(c, "pageIdx", 0);
        if (!ct.empty()) b.pdfChapters.push_back({std::move(ct), std::max(0, cIdx)});
      }
    }
    if (!b.id.empty() && !b.filePath.empty()) {
      out.push_back(std::move(b));
    }
  }
  return out;
}

void applyProgress(std::vector<BookItem>& books, const json& progJson) {
  if (!progJson.is_object() || !progJson.contains("books") || !progJson["books"].is_object()) return;
  const auto& map = progJson["books"];
  for (auto& b : books) {
    if (!map.contains(b.id) || !map[b.id].is_object()) continue;
    const auto& s = map[b.id];
    bool isTextBook = (b.format == BookFormat::EPUB || b.format == BookFormat::TXT);
    int savedTot = jInt(s, "totalPages", 0);
    if (isTextBook && savedTot > 0) {
      b.totalPages = savedTot;
      b.savedTotalPages = savedTot;
    }
    if (isTextBook && s.contains("charOffset") && s["charOffset"].is_number()) {
      b.savedCharOffset = static_cast<size_t>(std::max<int64_t>(0, jI64(s, "charOffset", 0)));
      b.hasSavedCharOffset = true;
    }
    int total = std::max(1, b.totalPages);
    int rawPage = std::max(0, jInt(s, "currentPage", 0));
    bool deferUpperClamp = b.needsPdfMeta || (isTextBook && savedTot <= 0);
    b.currentPage = deferUpperClamp ? rawPage : std::min(total - 1, rawPage);
    b.hasOpened = jBool(s, "hasOpened", false) || rawPage > 0;
    b.lastOpenedAt = jI64(s, "lastOpenedAt", 0);
    b.readingSeconds = std::max<int64_t>(0, jI64(s, "readingSeconds", 0));
    b.favorite = jBool(s, "favorite", false);
    if (s.contains("bookmarks") && s["bookmarks"].is_array()) {
      b.bookmarks.clear();
      for (const auto& p : s["bookmarks"]) {
        if (!p.is_number()) continue;
        int pi = static_cast<int>(std::llround(p.get<double>()));
        if (pi >= 0 && (deferUpperClamp || pi < total)) {
          b.bookmarks.push_back(pi);
        }
      }
      std::sort(b.bookmarks.begin(), b.bookmarks.end());
      b.bookmarks.erase(std::unique(b.bookmarks.begin(), b.bookmarks.end()), b.bookmarks.end());
    }
    if (isTextBook && s.contains("bookmarkOffsets") && s["bookmarkOffsets"].is_array()) {
      b.bookmarkOffsets.clear();
      for (const auto& off : s["bookmarkOffsets"]) {
        if (!off.is_number()) continue;
        int64_t rawOff = static_cast<int64_t>(std::llround(off.get<double>()));
        if (rawOff >= 0) {
          b.bookmarkOffsets.push_back(static_cast<size_t>(rawOff));
        }
      }
      std::sort(b.bookmarkOffsets.begin(), b.bookmarkOffsets.end());
      b.bookmarkOffsets.erase(std::unique(b.bookmarkOffsets.begin(), b.bookmarkOffsets.end()),
                              b.bookmarkOffsets.end());
    }
  }
}

PersistedStateBundle parseSettingsBundle(const json& sj) {
  PersistedStateBundle out;
  if (!sj.is_object() || sj.empty()) return out;
  out.hasSaved = true;
  if (sj.contains("settings") && sj["settings"].is_object()) {
    const auto& s = sj["settings"];
    out.settings.sfxEnabled = jBool(s, "sfxEnabled", out.settings.sfxEnabled);
    out.settings.sfxVolume = std::clamp(jFlt(s, "sfxVolume", out.settings.sfxVolume), 0.0f, 1.0f);
    out.settings.showHints = jBool(s, "showHints", out.settings.showHints);
    out.settings.libraryCoverAmbient = (jStr(s, "libraryAmbientMode", "default") == "cover");
    std::string sortId = jStr(s, "sortBy", "default");
    for (int i = 0; i < 9; ++i) {
      if (getSortModes()[i].id == sortId) out.settings.sortBy = getSortModes()[i].mode;
    }
    std::string pt = jStr(s, "pageTurnMode", "curl");
    if (pt == "fade") out.settings.pageTurnMode = PageTurnMode::Fade;
    else if (pt == "slide") out.settings.pageTurnMode = PageTurnMode::Slide;
    else if (pt == "instant") out.settings.pageTurnMode = PageTurnMode::Instant;
    else out.settings.pageTurnMode = PageTurnMode::Curl;

    std::string th = jStr(s, "readerTheme", "sepia");
    if (th == "paper") out.settings.readerTheme = ReaderTheme::Paper;
    else if (th == "slate") out.settings.readerTheme = ReaderTheme::Slate;
    else if (th == "midnight") out.settings.readerTheme = ReaderTheme::Midnight;
    else if (th == "matcha") out.settings.readerTheme = ReaderTheme::Matcha;
    else out.settings.readerTheme = ReaderTheme::Sepia;

    out.settings.fontSize = std::clamp(jInt(s, "fontSize", 16), 13, 24);
    out.settings.lineHeight = std::clamp(jFlt(s, "lineHeight", 1.65f), 1.1f, 2.5f);
    out.settings.brightness = std::clamp(jInt(s, "brightness", 100), 20, 100);
    out.settings.warmth = std::clamp(jInt(s, "warmth", 12), 0, 65);
    out.settings.uiBrightness = std::clamp(jInt(s, "uiBrightness", 100), 60, 160);
    out.settings.uiTone = std::clamp(jInt(s, "uiTone", 0), -50, 50);
    out.settings.twoPageSpread = jBool(s, "twoPageSpread", true);
    int rot = jInt(s, "rotation", 0);
    if (rot == 90 || rot == 180 || rot == 270) out.settings.rotation = rot;
    out.settings.fontSerif = (jStr(s, "fontFamily", "serif") == "serif");
    out.settings.imageBgEdgeMatch = (jStr(s, "imageBgMode", "theme") == "edge");
    out.settings.smartAutoCrop = jBool(s, "smartAutoCrop", false);
    out.settings.showReaderStats = jBool(s, "showReaderStats", false);
  }
  out.activeFolder = jStr(sj, "activeFolder", "all");
  std::string vm = jStr(sj, "viewMode", "coverflow");
  for (int i = 0; i < 8; ++i) {
    if (getViewModes()[i].id == vm) out.viewMode = getViewModes()[i].mode;
  }
  out.selectedIndex = std::max(0, jInt(sj, "selectedIndex", 0));
  out.activeBookId = jStr(sj, "activeBookId");
  out.sphereTilt = jFlt(sj, "sphereTilt", 0.0f);
  out.showReaderHud = jBool(sj, "showReaderHud", false);
  return out;
}

} // namespace

PersistedStateBundle BookStore::loadInitial(std::vector<BookItem>& outBooks,
                                            std::vector<FolderTab>& outFolders,
                                            bool& outFirstScan) {
  json sj = readJsonSafe(settingsFile_, json::object());
  json pj = readJsonSafe(progressFile_, json::object());
  if (!pj.is_object() || pj.empty()) pj = readJsonSafe(backupProgressFile_, json::object());
  PersistedStateBundle bundle = parseSettingsBundle(sj);

  json cj = json::object();
  {
    std::lock_guard<std::mutex> lock(cacheFileMtx_);
    cj = readJsonSafe(cacheFile_, json::object());
  }
  std::vector<BookItem> rawBooks = parseCachedBooks(cj);
  outFirstScan = false;
  if (rawBooks.empty()) {
    rawBooks = scanBooksDirectory({});
    outFirstScan = true;
  } else {
    std::lock_guard<std::mutex> lock(indexMtx_);
    bookPathById_.clear();
    for (const auto& b : rawBooks) bookPathById_[b.id] = b.filePath;
  }

  applyProgress(rawBooks, pj);
  outBooks = std::move(rawBooks);
  int dummyCount = 0;
  outFolders = buildFolderTabs(outBooks, dummyCount);
  requestPdfMetaScan(outBooks);
  return bundle;
}

void BookStore::rescan(std::vector<BookItem>& ioBooks,
                       std::vector<FolderTab>& outFolders,
                       int& outFolderCount) {
  json pj = readJsonSafe(progressFile_, json::object());
  if (!pj.is_object() || pj.empty()) pj = readJsonSafe(backupProgressFile_, json::object());
  json cj = json::object();
  {
    std::lock_guard<std::mutex> lock(cacheFileMtx_);
    cj = readJsonSafe(cacheFile_, json::object());
  }
  std::vector<BookItem> prevList = parseCachedBooks(cj);
  std::vector<BookItem> rawBooks = scanBooksDirectory(prevList);
  applyProgress(rawBooks, pj);
  ioBooks = std::move(rawBooks);
  outFolders = buildFolderTabs(ioBooks, outFolderCount);
  requestPdfMetaScan(ioBooks);
}

void BookStore::saveState(const PersistedStateBundle& bundle,
                          const std::vector<BookItem>& books) {
  json sj;
  sj["settings"] = {
    {"sfxEnabled", bundle.settings.sfxEnabled},
    {"sfxVolume", bundle.settings.sfxVolume},
    {"showHints", bundle.settings.showHints},
    {"libraryAmbientMode", bundle.settings.libraryCoverAmbient ? "cover" : "default"},
    {"sortBy", getSortModes()[static_cast<int>(bundle.settings.sortBy)].id},
    {"pageTurnMode", bundle.settings.pageTurnMode == PageTurnMode::Curl ? "curl"
                      : bundle.settings.pageTurnMode == PageTurnMode::Fade ? "fade"
                      : bundle.settings.pageTurnMode == PageTurnMode::Slide ? "slide"
                      : "instant"},
    {"readerTheme", getThemePalette(bundle.settings.readerTheme).id},
    {"fontSize", bundle.settings.fontSize},
    {"lineHeight", bundle.settings.lineHeight},
    {"brightness", bundle.settings.brightness},
    {"warmth", bundle.settings.warmth},
    {"uiBrightness", bundle.settings.uiBrightness},
    {"uiTone", bundle.settings.uiTone},
    {"twoPageSpread", bundle.settings.twoPageSpread},
    {"rotation", bundle.settings.rotation},
    {"fontFamily", bundle.settings.fontSerif ? "serif" : "sans"},
    {"imageBgMode", bundle.settings.imageBgEdgeMatch ? "edge" : "theme"},
    {"smartAutoCrop", bundle.settings.smartAutoCrop},
    {"showReaderStats", bundle.settings.showReaderStats},
  };
  sj["activeFolder"] = bundle.activeFolder;
  sj["viewMode"] = getViewModes()[static_cast<int>(bundle.viewMode)].id;
  sj["selectedIndex"] = bundle.selectedIndex;
  sj["activeBookId"] = bundle.activeBookId.empty() ? json(nullptr) : json(bundle.activeBookId);
  sj["sphereTilt"] = bundle.sphereTilt;
  sj["showReaderHud"] = bundle.showReaderHud;
  writeJsonAtomic(settingsFile_, sj);

  json pbooks = json::object();
  for (const auto& b : books) {
    json pb = {
      {"currentPage", b.currentPage},
      {"hasOpened", b.hasOpened || b.currentPage > 0},
      {"lastOpenedAt", b.lastOpenedAt},
      {"readingSeconds", b.readingSeconds},
      {"favorite", b.favorite},
      {"bookmarks", b.bookmarks},
    };
    if (b.format == BookFormat::EPUB || b.format == BookFormat::TXT) {
      pb["totalPages"] = std::max(1, b.totalPages);
      if (b.hasSavedCharOffset || b.hasOpened || b.currentPage > 0) {
        pb["charOffset"] = static_cast<int64_t>(b.savedCharOffset);
      }
      if (!b.bookmarkOffsets.empty()) {
        json offs = json::array();
        for (size_t off : b.bookmarkOffsets) {
          offs.push_back(static_cast<int64_t>(off));
        }
        pb["bookmarkOffsets"] = std::move(offs);
      }
    }
    pbooks[b.id] = std::move(pb);
  }
  json pj = {{"books", pbooks}};
  writeJsonAtomic(progressFile_, pj);
  writeJsonAtomic(backupProgressFile_, pj);
}

bool BookStore::loadBookPages(BookItem& book) {
  if (book.pagesLoaded && !book.pages.empty()) return true;
  std::error_code ec;
  if (!isContainedPath(booksDir_, book.filePath) || !fs::exists(book.filePath, ec)) return false;

  if (book.format == BookFormat::EPUB) {
    auto epub = parseEpub(book.filePath, true, book.id);
    {
      std::lock_guard<std::mutex> lock(indexMtx_);
      epubImagesById_[book.id] = std::move(epub.imageEntries);
    }
    book.textChapters = std::move(epub.chapters);
    book.textLayoutSig.clear();
    if (epub.charCount > 0) {
      book.charCount = epub.charCount;
      book.wordCount = epub.wordCount;
    }
    if (epub.chapterCount > 0) book.chapterCount = epub.chapterCount;
    book.pages = std::move(epub.pages);
    if (book.savedTotalPages <= 0 && !book.hasSavedCharOffset) {
      book.totalPages = std::max(1, static_cast<int>(book.pages.size()));
      book.currentPage = std::min(book.currentPage, book.totalPages - 1);
    }
    book.pagesLoaded = true;
    return true;
  }

  if (book.format == BookFormat::CBZ) {
    auto entries = listCbzEntries(book.filePath);
    {
      std::lock_guard<std::mutex> lock(indexMtx_);
      cbzEntriesById_[book.id] = entries;
    }
    book.pages.clear();
    for (size_t i = 0; i < entries.size(); ++i) {
      std::string dir = fs::path(entries[i]).parent_path().filename().string();
      BookPage pg;
      pg.chapter = (!dir.empty() && dir != ".") ? dir : ("Trang " + std::to_string(i + 1));
      pg.imageKey = "cbz:" + book.id + ":" + std::to_string(i);
      pg.isImagePage = true;
      book.pages.push_back(std::move(pg));
    }
    if (book.pages.empty()) {
      BookPage pg;
      pg.chapter = book.title;
      pg.paragraphs = {"Không tìm thấy trang ảnh hợp lệ trong tệp CBZ."};
      book.pages.push_back(std::move(pg));
    }
    book.totalPages = std::max(1, static_cast<int>(book.pages.size()));
    book.currentPage = std::min(book.currentPage, book.totalPages - 1);
    book.bookmarks.erase(std::remove_if(book.bookmarks.begin(), book.bookmarks.end(),
                                        [&](int p) { return p < 0 || p >= book.totalPages; }),
                         book.bookmarks.end());
    book.pagesLoaded = true;
    return true;
  }

  if (book.format == BookFormat::TXT) {
    std::string text = readFileString(book.filePath);
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB &&
        static_cast<unsigned char>(text[2]) == 0xBF) {
      text.erase(0, 3);
    }
    std::vector<std::string> rawLines;
    std::istringstream iss(text);
    std::string line;
    int blankCount = 0;
    int nonBlankCount = 0;
    size_t totalNonBlankLen = 0;
    while (std::getline(iss, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      std::string trimmed = collapseWhitespace(line);
      if (trimmed.empty()) {
        ++blankCount;
      } else {
        ++nonBlankCount;
        totalNonBlankLen += trimmed.size();
      }
      rawLines.push_back(std::move(trimmed));
    }
    double avgLen = (nonBlankCount > 0) ? (static_cast<double>(totalNonBlankLen) / nonBlankCount) : 0.0;
    bool hardWrappedGutenberg = (blankCount >= 2 && avgLen < 96.0);

    std::vector<std::string> paras;
    if (hardWrappedGutenberg) {
      std::string curPara;
      for (const auto& l : rawLines) {
        if (l.empty()) {
          if (!curPara.empty()) {
            paras.push_back(std::move(curPara));
            curPara.clear();
          }
        } else {
          if (!curPara.empty()) curPara.push_back(' ');
          curPara += l;
        }
      }
      if (!curPara.empty()) paras.push_back(std::move(curPara));
    } else {
      for (auto& l : rawLines) {
        if (!l.empty()) paras.push_back(std::move(l));
      }
    }
    if (paras.empty()) {
      paras.push_back("Tệp văn bản trống.");
    }
    book.textChapters.clear();
    book.textChapters.push_back({book.title, book.title, paras});
    book.textLayoutSig.clear();
    book.pages = paginateParagraphs(book.title, book.title, paras);
    if (book.pages.empty()) {
      BookPage pg;
      pg.chapter = book.title;
      pg.paragraphs = {"Tệp văn bản trống."};
      book.pages.push_back(std::move(pg));
    }
    if (book.savedTotalPages <= 0 && !book.hasSavedCharOffset) {
      book.totalPages = std::max(1, static_cast<int>(book.pages.size()));
      book.currentPage = std::min(book.currentPage, book.totalPages - 1);
    }
    book.pagesLoaded = true;
    return true;
  }

  if (book.format == BookFormat::PDF) {
    // Open via MuPDF briefly on caller or populate placeholders immediately and update async
    fz_context* ctx = fz_new_context(nullptr, nullptr, 64 << 20);
    if (ctx) {
      fz_register_document_handlers(ctx);
      fz_document* doc = nullptr;
      fz_try(ctx) {
        doc = fz_open_document(ctx, book.filePath.c_str());
        int n = std::max(1, fz_count_pages(ctx, doc));
        book.totalPages = n;
        fz_outline* outline = fz_load_outline(ctx, doc);
        if (outline) {
          book.pdfChapters.clear();
          std::function<void(fz_outline*)> walkOut = [&](fz_outline* node) {
            for (; node && book.pdfChapters.size() < 240; node = node->next) {
              if (node->title && node->page.page >= 0 && node->page.page < n) {
                std::string t = collapseWhitespace(node->title);
                if (!t.empty()) book.pdfChapters.push_back({t, node->page.page});
              }
              if (node->down) walkOut(node->down);
            }
          };
          walkOut(outline);
          fz_drop_outline(ctx, outline);
          if (!book.pdfChapters.empty()) {
            book.chapterCount = static_cast<int>(book.pdfChapters.size());
          }
        }
      }
      fz_always(ctx) {
        fz_drop_document(ctx, doc);
      }
      fz_catch(ctx) {}
      fz_drop_context(ctx);
    }

    book.pages.clear();
    book.pages.reserve(static_cast<size_t>(book.totalPages));
    for (int i = 0; i < book.totalPages; ++i) {
      BookPage pg;
      pg.chapter = "Trang " + std::to_string(i + 1);
      pg.imageKey = "pdf:" + book.id + ":" + std::to_string(i);
      pg.isImagePage = true;
      book.pages.push_back(std::move(pg));
    }
    book.currentPage = std::min(book.currentPage, book.totalPages - 1);
    book.bookmarks.erase(std::remove_if(book.bookmarks.begin(), book.bookmarks.end(),
                                        [&](int p) { return p < 0 || p >= book.totalPages; }),
                         book.bookmarks.end());
    book.pagesLoaded = true;
    return true;
  }

  return false;
}

void BookStore::requestPdfMetaScan(const std::vector<BookItem>& books) {
  std::lock_guard<std::mutex> lock(jobMtx_);
  for (const auto& b : books) {
    if (b.format == BookFormat::PDF && b.needsPdfMeta) {
      WorkerJob job;
      job.kind = WorkerJob::Kind::PdfMeta;
      job.bookId = b.id;
      job.filePath = b.filePath;
      jobQueue_.push_back(std::move(job));
    }
  }
  jobCv_.notify_one();
}

void BookStore::requestImageDecode(const std::string& key, int targetWidth) {
  if (key.empty()) return;
  WorkerJob job;
  job.key = key;
  job.targetWidth = targetWidth;

  if (key.rfind("thumb:", 0) == 0) {
    job.kind = WorkerJob::Kind::ThumbFile;
    job.bookId = key.substr(6);
    if (job.bookId.empty()) return;
    job.filePath = (fs::path(thumbsDir_) / (job.bookId + ".jpg")).string();
  } else if (key.rfind("cbz:", 0) == 0 || key.rfind("pdf:", 0) == 0 || key.rfind("epub:", 0) == 0) {
    size_t prefixLen = (key[0] == 'e') ? 5 : 4;
    size_t c1 = key.find(':', prefixLen);
    if (c1 == std::string::npos) return;
    job.bookId = key.substr(prefixLen, c1 - prefixLen);
    job.pageIdx = std::atoi(key.substr(c1 + 1).c_str());
    {
      std::lock_guard<std::mutex> lock(indexMtx_);
      auto it = bookPathById_.find(job.bookId);
      if (it == bookPathById_.end()) return;
      job.filePath = it->second;
    }
    job.kind = (key[0] == 'c') ? WorkerJob::Kind::CbzPage
             : (key[0] == 'e') ? WorkerJob::Kind::EpubImage
                               : WorkerJob::Kind::PdfPage;
  } else {
    job.kind = WorkerJob::Kind::ThumbFile;
    job.filePath = key;
  }

  std::lock_guard<std::mutex> lock(jobMtx_);
  bool isPageJob = (job.kind == WorkerJob::Kind::PdfPage ||
                    job.kind == WorkerJob::Kind::CbzPage ||
                    job.kind == WorkerJob::Kind::EpubImage);
  for (auto it = jobQueue_.begin(); it != jobQueue_.end(); ++it) {
    if (it->key == key) {
      if (isPageJob && it != jobQueue_.begin()) {
        WorkerJob promoted = std::move(*it);
        jobQueue_.erase(it);
        jobQueue_.push_front(std::move(promoted));
        jobCv_.notify_one();
      }
      return;
    }
  }
  // Prioritize active page renders ahead of background thumbnails/PDF meta
  if (isPageJob) {
    jobQueue_.push_front(std::move(job));
  } else {
    jobQueue_.push_back(std::move(job));
  }
  jobCv_.notify_one();
}

void BookStore::closeBookResources(const std::string& bookId) {
  std::lock_guard<std::mutex> lock(jobMtx_);
  jobQueue_.erase(
      std::remove_if(jobQueue_.begin(), jobQueue_.end(), [&](const WorkerJob& j) {
        return (j.kind == WorkerJob::Kind::PdfPage ||
                j.kind == WorkerJob::Kind::CbzPage ||
                j.kind == WorkerJob::Kind::EpubImage) &&
               j.bookId == bookId;
      }),
      jobQueue_.end());
}

void BookStore::pollWorkerResults(std::vector<DecodedImage>& outImages,
                                  std::vector<PdfMetaUpdate>& outPdfUpdates) {
  std::lock_guard<std::mutex> lock(outMtx_);
  if (!readyImages_.empty()) {
    outImages.insert(outImages.end(),
                     std::make_move_iterator(readyImages_.begin()),
                     std::make_move_iterator(readyImages_.end()));
    readyImages_.clear();
  }
  if (!readyPdfUpdates_.empty()) {
    outPdfUpdates.insert(outPdfUpdates.end(),
                         std::make_move_iterator(readyPdfUpdates_.begin()),
                         std::make_move_iterator(readyPdfUpdates_.end()));
    readyPdfUpdates_.clear();
  }
}

void BookStore::workerLoop() {
  fz_context* ctx = fz_new_context(nullptr, nullptr, 128 << 20);
  if (ctx) fz_register_document_handlers(ctx);

  std::string openPdfPath;
  fz_document* openPdfDoc = nullptr;

  auto ensurePdfOpen = [&](const std::string& path) -> fz_document* {
    if (!ctx) return nullptr;
    if (openPdfDoc && openPdfPath == path) return openPdfDoc;
    if (openPdfDoc) {
      fz_drop_document(ctx, openPdfDoc);
      openPdfDoc = nullptr;
      openPdfPath.clear();
    }
    fz_try(ctx) {
      openPdfDoc = fz_open_document(ctx, path.c_str());
      openPdfPath = path;
    }
    fz_catch(ctx) {
      openPdfDoc = nullptr;
      openPdfPath.clear();
    }
    return openPdfDoc;
  };

  while (!stopWorker_.load()) {
    WorkerJob job;
    {
      std::unique_lock<std::mutex> lock(jobMtx_);
      jobCv_.wait(lock, [&] { return stopWorker_.load() || !jobQueue_.empty(); });
      if (stopWorker_.load()) break;
      job = std::move(jobQueue_.front());
      jobQueue_.pop_front();
    }

    auto notifyWake = [&]() {
      std::function<void()> cb;
      {
        std::lock_guard<std::mutex> wl(wakeMtx_);
        cb = wakeCallback_;
      }
      if (cb) cb();
    };

    if (job.kind == WorkerJob::Kind::ThumbFile) {
      std::vector<uint8_t> buf;
      DecodedImage img;
      img.key = job.key;
      if (readFileBytes(job.filePath, buf)) {
        img.ok = decodeImageBufferToRGBA(ctx, buf.data(), buf.size(), 420, img.width, img.height, img.rgba);
        if (img.ok) {
          img.dominantColor = computeCoverAmbientColor(img.rgba.data(), img.width, img.height);
          img.hasDominantColor = true;
        }
      }
      {
        std::lock_guard<std::mutex> lock(outMtx_);
        readyImages_.push_back(std::move(img));
      }
      notifyWake();
    } else if (job.kind == WorkerJob::Kind::CbzPage) {
      std::vector<std::string> entries;
      {
        std::lock_guard<std::mutex> lock(indexMtx_);
        auto it = cbzEntriesById_.find(job.bookId);
        if (it != cbzEntriesById_.end()) entries = it->second;
      }
      if (entries.empty()) entries = listCbzEntries(job.filePath);

      DecodedImage img;
      img.key = job.key;
      if (job.pageIdx >= 0 && job.pageIdx < static_cast<int>(entries.size())) {
        mz_zip_archive zip{};
        if (mz_zip_reader_init_file(&zip, job.filePath.c_str(), 0)) {
          int eidx = mz_zip_reader_locate_file(&zip, entries[job.pageIdx].c_str(), nullptr, 0);
          if (eidx >= 0) {
            size_t sz = 0;
            void* ptr = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(eidx), &sz, 0);
            if (ptr) {
              img.ok = decodeImageBufferToRGBA(ctx, static_cast<const uint8_t*>(ptr), sz, job.targetWidth, img.width, img.height, img.rgba);
              if (img.ok) {
                img.hasEdgeColor = computePageEdgeProfile(img.rgba.data(), img.width, img.height, img.edgeProfile);
                img.edgeColor = img.edgeProfile.avg;
                if (computePageAutoCropBox(img.rgba.data(), img.width, img.height, img.cropBox)) {
                  int cx0 = static_cast<int>(std::round(img.cropBox.x0 * img.width));
                  int cy0 = static_cast<int>(std::round(img.cropBox.y0 * img.height));
                  int cx1 = static_cast<int>(std::round(img.cropBox.x1 * img.width));
                  int cy1 = static_cast<int>(std::round(img.cropBox.y1 * img.height));
                  if (!computePageEdgeProfileRect(img.rgba.data(), img.width, img.height,
                                                  cx0, cy0, cx1, cy1, img.cropEdgeProfile)) {
                    img.cropEdgeProfile = img.edgeProfile;
                  }
                } else {
                  img.cropEdgeProfile = img.edgeProfile;
                }
              }
              mz_free(ptr);
            }
          }
          mz_zip_reader_end(&zip);
        }
      }
      {
        std::lock_guard<std::mutex> lock(outMtx_);
        readyImages_.push_back(std::move(img));
      }
      notifyWake();
    } else if (job.kind == WorkerJob::Kind::EpubImage) {
      std::string entryName;
      {
        std::lock_guard<std::mutex> lock(indexMtx_);
        auto it = epubImagesById_.find(job.bookId);
        if (it != epubImagesById_.end() &&
            job.pageIdx >= 0 &&
            job.pageIdx < static_cast<int>(it->second.size())) {
          entryName = it->second[static_cast<size_t>(job.pageIdx)];
        }
      }

      DecodedImage img;
      img.key = job.key;
      if (!entryName.empty()) {
        mz_zip_archive zip{};
        if (mz_zip_reader_init_file(&zip, job.filePath.c_str(), 0)) {
          int eidx = mz_zip_reader_locate_file(&zip, entryName.c_str(), nullptr, 0);
          if (eidx >= 0) {
            size_t sz = 0;
            void* ptr = mz_zip_reader_extract_to_heap(&zip, static_cast<mz_uint>(eidx), &sz, 0);
            if (ptr) {
              img.ok = decodeImageBufferToRGBA(ctx, static_cast<const uint8_t*>(ptr), sz, job.targetWidth, img.width, img.height, img.rgba);
              if (img.ok) {
                img.hasEdgeColor = computePageEdgeProfile(img.rgba.data(), img.width, img.height, img.edgeProfile);
                img.edgeColor = img.edgeProfile.avg;
                img.cropEdgeProfile = img.edgeProfile;
              }
              mz_free(ptr);
            }
          }
          mz_zip_reader_end(&zip);
        }
      }
      {
        std::lock_guard<std::mutex> lock(outMtx_);
        readyImages_.push_back(std::move(img));
      }
      notifyWake();
    } else if (job.kind == WorkerJob::Kind::PdfPage) {
      DecodedImage img;
      img.key = job.key;
      fz_document* doc = ensurePdfOpen(job.filePath);
      if (doc && ctx) {
        fz_page* page = nullptr;
        fz_pixmap* pix = nullptr;
        fz_try(ctx) {
          int total = fz_count_pages(ctx, doc);
          int pIdx = std::max(0, std::min(total - 1, job.pageIdx));
          page = fz_load_page(ctx, doc, pIdx);
          fz_rect bounds = fz_bound_page(ctx, page);
          float pw = std::max(1.0f, bounds.x1 - bounds.x0);
          float scale = std::max(0.5f, std::min(2.5f, static_cast<float>(job.targetWidth) / pw));
          fz_matrix ctm = fz_scale(scale, scale);
          pix = fz_new_pixmap_from_page(ctx, page, ctm, fz_device_rgb(ctx), 0);
          int w = fz_pixmap_width(ctx, pix);
          int h = fz_pixmap_height(ctx, pix);
          int stride = fz_pixmap_stride(ctx, pix);
          const uint8_t* src = fz_pixmap_samples(ctx, pix);
          if (w > 0 && h > 0 && src) {
            img.width = w;
            img.height = h;
            img.rgba.resize(static_cast<size_t>(w) * h * 4);
            for (int y = 0; y < h; ++y) {
              const uint8_t* row = src + y * stride;
              uint8_t* dst = &img.rgba[static_cast<size_t>(y) * w * 4];
              for (int x = 0; x < w; ++x) {
                dst[x * 4 + 0] = row[x * 3 + 0];
                dst[x * 4 + 1] = row[x * 3 + 1];
                dst[x * 4 + 2] = row[x * 3 + 2];
                dst[x * 4 + 3] = 255;
              }
            }
            img.ok = true;
            img.hasEdgeColor = computePageEdgeProfile(img.rgba.data(), img.width, img.height, img.edgeProfile);
            img.edgeColor = img.edgeProfile.avg;
            if (computePageAutoCropBox(img.rgba.data(), img.width, img.height, img.cropBox)) {
              int cx0 = static_cast<int>(std::round(img.cropBox.x0 * img.width));
              int cy0 = static_cast<int>(std::round(img.cropBox.y0 * img.height));
              int cx1 = static_cast<int>(std::round(img.cropBox.x1 * img.width));
              int cy1 = static_cast<int>(std::round(img.cropBox.y1 * img.height));
              if (!computePageEdgeProfileRect(img.rgba.data(), img.width, img.height,
                                              cx0, cy0, cx1, cy1, img.cropEdgeProfile)) {
                img.cropEdgeProfile = img.edgeProfile;
              }
            } else {
              img.cropEdgeProfile = img.edgeProfile;
            }
          }
        }
        fz_always(ctx) {
          fz_drop_pixmap(ctx, pix);
          fz_drop_page(ctx, page);
        }
        fz_catch(ctx) {}
      }
      {
        std::lock_guard<std::mutex> lock(outMtx_);
        readyImages_.push_back(std::move(img));
      }
      notifyWake();
    } else if (job.kind == WorkerJob::Kind::PdfMeta) {
      fz_document* doc = ensurePdfOpen(job.filePath);
      if (doc && ctx) {
        PdfMetaUpdate upd;
        upd.bookId = job.bookId;
        fz_page* page1 = nullptr;
        fz_pixmap* pix = nullptr;
        fz_try(ctx) {
          upd.totalPages = std::max(1, fz_count_pages(ctx, doc));
          auto getMeta = [&](const char* k) -> std::string {
            char buf[512];
            buf[0] = '\0';
            if (fz_lookup_metadata(ctx, doc, k, buf, sizeof(buf)) > 0) {
              return collapseWhitespace(buf);
            }
            return {};
          };
          upd.title = getMeta(FZ_META_INFO_TITLE);
          upd.author = getMeta(FZ_META_INFO_AUTHOR);
          upd.pdfMeta.subject = getMeta("info:Subject");
          upd.pdfMeta.keywords = getMeta("info:Keywords");
          upd.pdfMeta.creator = getMeta("info:Creator");
          upd.pdfMeta.producer = getMeta("info:Producer");
          upd.pdfMeta.version = getMeta(FZ_META_FORMAT);

          fz_outline* outline = fz_load_outline(ctx, doc);
          if (outline) {
            std::function<void(fz_outline*)> walkOut = [&](fz_outline* node) {
              for (; node && upd.pdfChapters.size() < 240; node = node->next) {
                if (node->title && node->page.page >= 0 && node->page.page < upd.totalPages) {
                  std::string t = collapseWhitespace(node->title);
                  if (!t.empty()) upd.pdfChapters.push_back({t, node->page.page});
                }
                if (node->down) walkOut(node->down);
              }
            };
            walkOut(outline);
            fz_drop_outline(ctx, outline);
          }

          std::error_code ec;
          fs::path thumbDst = fs::path(thumbsDir_) / (job.bookId + ".jpg");
          if (!fs::exists(thumbDst, ec)) {
            page1 = fz_load_page(ctx, doc, 0);
            fz_rect b = fz_bound_page(ctx, page1);
            float scale = std::max(0.25f, std::min(2.0f, 300.0f / std::max(1.0f, b.x1 - b.x0)));
            pix = fz_new_pixmap_from_page(ctx, page1, fz_scale(scale, scale), fz_device_rgb(ctx), 0);
            int w = fz_pixmap_width(ctx, pix);
            int h = fz_pixmap_height(ctx, pix);
            int stride = fz_pixmap_stride(ctx, pix);
            const uint8_t* src = fz_pixmap_samples(ctx, pix);
            if (w > 0 && h > 0 && src) {
              std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
              for (int y = 0; y < h; ++y) {
                const uint8_t* row = src + y * stride;
                uint8_t* dst = &rgba[static_cast<size_t>(y) * w * 4];
                for (int x = 0; x < w; ++x) {
                  dst[x * 4 + 0] = row[x * 3 + 0];
                  dst[x * 4 + 1] = row[x * 3 + 1];
                  dst[x * 4 + 2] = row[x * 3 + 2];
                  dst[x * 4 + 3] = 255;
                }
              }
              saveRgbaAsJpegThumb(thumbDst.string(), w, h, rgba.data());
              upd.coverImagePath = thumbDst.string();
              upd.thumbAmbientColor = computeCoverAmbientColor(rgba.data(), w, h);
              upd.hasThumbAmbient = true;
            }
          } else {
            upd.coverImagePath = thumbDst.string();
          }
        }
        fz_always(ctx) {
          fz_drop_pixmap(ctx, pix);
          fz_drop_page(ctx, page1);
        }
        fz_catch(ctx) {}

        // Update cache.json entry safely
        {
          std::lock_guard<std::mutex> lock(cacheFileMtx_);
          json cj = readJsonSafe(cacheFile_, {{"version", 3}, {"books", json::array()}});
          if (cj.is_object() && cj.contains("books") && cj["books"].is_array()) {
            for (auto& bj : cj["books"]) {
              if (!bj.is_object()) continue;
              if (jStr(bj, "id") == job.bookId) {
                bj["totalPages"] = upd.totalPages;
                bj["needsPdfMeta"] = false;
                if (!upd.title.empty()) bj["title"] = upd.title;
                if (!upd.author.empty()) bj["author"] = upd.author;
                if (!upd.coverImagePath.empty() && jStr(bj, "coverImagePath").empty()) {
                  bj["coverImagePath"] = upd.coverImagePath;
                }
                if (upd.hasThumbAmbient) {
                  bj["thumbAmbient"] = {
                    upd.thumbAmbientColor.r, upd.thumbAmbientColor.g,
                    upd.thumbAmbientColor.b, upd.thumbAmbientColor.a
                  };
                }
                if (!upd.pdfChapters.empty()) {
                  bj["chapterCount"] = upd.pdfChapters.size();
                  json ch = json::array();
                  for (const auto& c : upd.pdfChapters) ch.push_back({{"title", c.title}, {"pageIdx", c.pageIdx}});
                  bj["pdfChapters"] = ch;
                }
                if (upd.pdfMeta.hasAny()) {
                  bj["pdfMeta"] = {
                    {"subject", upd.pdfMeta.subject},
                    {"keywords", upd.pdfMeta.keywords},
                    {"creator", upd.pdfMeta.creator},
                    {"producer", upd.pdfMeta.producer},
                    {"version", upd.pdfMeta.version},
                  };
                }
                break;
              }
            }
            writeJsonAtomic(cacheFile_, cj);
          }
        }

        {
          std::lock_guard<std::mutex> lock(outMtx_);
          readyPdfUpdates_.push_back(std::move(upd));
        }
        notifyWake();
      }
    }
  }

  if (openPdfDoc && ctx) fz_drop_document(ctx, openPdfDoc);
  if (ctx) fz_drop_context(ctx);
}

BatteryInfo BookStore::readBatterySysfs() {
  BatteryInfo info{88, false};
  const std::string psRoot = "/sys/class/power_supply";
  std::error_code ec;
  if (!fs::exists(psRoot, ec)) return info;

  bool externalOnline = false;
  std::vector<std::string> supplies;
  for (const auto& entry : fs::directory_iterator(psRoot, ec)) {
    std::string name = entry.path().filename().string();
    supplies.push_back(name);
    fs::path onlinePath = entry.path() / "online";
    if (fs::exists(onlinePath, ec)) {
      std::string typeStr = toLowerAscii(collapseWhitespace(readFileString((entry.path() / "type").string())));
      if (typeStr != "battery") {
        if (collapseWhitespace(readFileString(onlinePath.string())) == "1") {
          externalOnline = true;
        }
      }
    }
  }

  std::sort(supplies.begin(), supplies.end(), [](const std::string& a, const std::string& b) {
    bool ab = toLowerAscii(a).find("bat") != std::string::npos;
    bool bb = toLowerAscii(b).find("bat") != std::string::npos;
    if (ab != bb) return ab > bb;
    return a < b;
  });

  for (const auto& name : supplies) {
    fs::path dir = fs::path(psRoot) / name;
    std::string typeVal = toLowerAscii(collapseWhitespace(readFileString((dir / "type").string())));
    if (!typeVal.empty() && typeVal != "battery") continue;
    if (collapseWhitespace(readFileString((dir / "present").string())) == "0") continue;
    std::string capStr = collapseWhitespace(readFileString((dir / "capacity").string()));
    if (capStr.empty()) continue;
    try {
      int lvl = std::max(0, std::min(100, std::stoi(capStr)));
      bool charging = externalOnline;
      std::string st = toLowerAscii(collapseWhitespace(readFileString((dir / "status").string())));
      if (st == "charging") charging = true;
      else if (st == "discharging") charging = false;
      info.level = lvl;
      info.charging = charging;
      return info;
    } catch (...) {}
  }
  return info;
}

void BookStore::readSystemStats(SystemStats& ioStats) {
  // 1. CPU usage from /proc/stat delta
  {
    static std::mutex cpuMtx;
    static uint64_t prevTotal = 0;
    static uint64_t prevActive = 0;
    std::ifstream ifs("/proc/stat");
    std::string line;
    if (ifs && std::getline(ifs, line)) {
      if (line.rfind("cpu ", 0) == 0) {
        std::istringstream iss(line.substr(4));
        uint64_t user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
        iss >> user >> nice >> sys >> idle >> iowait >> irq >> softirq >> steal;
        uint64_t active = user + nice + sys + irq + softirq + steal;
        uint64_t total = active + idle + iowait;
        std::lock_guard<std::mutex> lock(cpuMtx);
        if (prevTotal > 0 && total > prevTotal) {
          uint64_t dTotal = total - prevTotal;
          uint64_t dActive = (active >= prevActive) ? (active - prevActive) : 0;
          int pct = static_cast<int>(std::llround((static_cast<double>(dActive) * 100.0) /
                                                  static_cast<double>(dTotal)));
          ioStats.cpuPct = std::clamp(pct, 0, 100);
          ioStats.hasCpu = true;
        }
        prevTotal = total;
        prevActive = active;
      }
    }
  }

  // 2. RAM usage from /proc/meminfo
  {
    std::ifstream ifs("/proc/meminfo");
    if (ifs) {
      int64_t totalKb = -1, availKb = -1, freeKb = -1, bufKb = 0, cacheKb = 0;
      std::string key;
      int64_t val = 0;
      std::string unit;
      while (ifs >> key >> val) {
        std::getline(ifs, unit);
        if (key == "MemTotal:") totalKb = val;
        else if (key == "MemAvailable:") availKb = val;
        else if (key == "MemFree:") freeKb = val;
        else if (key == "Buffers:") bufKb = val;
        else if (key == "Cached:") cacheKb = val;
        if (totalKb >= 0 && availKb >= 0) break;
      }
      if (availKb < 0 && freeKb >= 0) availKb = freeKb + bufKb + cacheKb;
      if (totalKb > 0 && availKb >= 0) {
        ioStats.ramTotalMb = static_cast<int>(totalKb / 1024);
        ioStats.ramUsedMb = std::max(0, static_cast<int>((totalKb - availKb) / 1024));
        ioStats.hasMem = true;
      }
    }
  }

  // 3. SoC/CPU temperature from Linux thermal sysfs
  {
    std::error_code ec;
    const std::string tzRoot = "/sys/class/thermal";
    if (fs::exists(tzRoot, ec)) {
      int preferredTemp = -1;
      int fallbackMaxTemp = -1;
      for (const auto& entry : fs::directory_iterator(tzRoot, ec)) {
        std::string name = entry.path().filename().string();
        if (name.rfind("thermal_zone", 0) != 0) continue;
        std::string tStr = collapseWhitespace(readFileString((entry.path() / "temp").string()));
        if (tStr.empty()) continue;
        try {
          long raw = std::stol(tStr);
          int degC = (raw > 1000) ? static_cast<int>(std::llround(raw / 1000.0)) : static_cast<int>(raw);
          if (degC < 5 || degC > 125) continue;
          std::string zType = toLowerAscii(collapseWhitespace(readFileString((entry.path() / "type").string())));
          if (zType.find("soc") != std::string::npos ||
              zType.find("cpu") != std::string::npos ||
              zType.find("gpu") != std::string::npos ||
              zType.find("center") != std::string::npos) {
            preferredTemp = std::max(preferredTemp, degC);
          } else {
            fallbackMaxTemp = std::max(fallbackMaxTemp, degC);
          }
        } catch (...) {}
      }
      int best = (preferredTemp > 0) ? preferredTemp : fallbackMaxTemp;
      if (best > 0) {
        ioStats.tempC = best;
        ioStats.hasTemp = true;
      }
    }
  }
}

std::vector<BookChapterEntry> BookStore::getBookChapters(const BookItem& book) {
  int total = std::max(1, std::max(book.totalPages, static_cast<int>(book.pages.size())));
  if (!book.pdfChapters.empty()) {
    struct RawChap {
      std::string title;
      int pageIdx;
    };
    std::vector<RawChap> sorted;
    sorted.reserve(book.pdfChapters.size());
    for (const auto& c : book.pdfChapters) {
      if (c.title.empty()) continue;
      int pIdx = std::max(0, std::min(total - 1, c.pageIdx));
      sorted.push_back({c.title, pIdx});
    }
    std::stable_sort(sorted.begin(), sorted.end(), [](const RawChap& a, const RawChap& b) {
      return a.pageIdx < b.pageIdx;
    });
    std::vector<BookChapterEntry> out;
    out.reserve(sorted.size());
    for (size_t i = 0; i < sorted.size(); ++i) {
      int pIdx = sorted[i].pageIdx;
      int nextIdx = (i + 1 < sorted.size()) ? sorted[i + 1].pageIdx : total;
      out.push_back({sorted[i].title, pIdx, std::max(1, nextIdx - pIdx)});
    }
    if (!out.empty()) return out;
  }
  if (book.pages.empty()) {
    return {{book.title, 0, total}};
  }
  std::vector<BookChapterEntry> chapters;
  for (int i = 0; i < static_cast<int>(book.pages.size()); ++i) {
    std::string cname = book.pages[i].chapter.empty() ? ("Trang " + std::to_string(i + 1)) : book.pages[i].chapter;
    if (!chapters.empty() && chapters.back().title == cname) {
      chapters.back().pageCount += 1;
    } else {
      chapters.push_back({cname, i, 1});
    }
  }
  return chapters;
}

void BookStore::getCurrentChapterInfo(const BookItem& book,
                                      int& outChapterIdx,
                                      int& outTotalChapters,
                                      std::string& outTitle,
                                      bool twoPageSpread) {
  auto chaps = getBookChapters(book);
  int total = std::max(1, std::max(book.totalPages, static_cast<int>(book.pages.size())));
  int pageIdx = std::max(0, std::min(total - 1, book.currentPage));
  int effectivePage = pageIdx;
  if (twoPageSpread && total > 1 && pageIdx > 0 && (pageIdx + 1 < total)) {
    effectivePage = pageIdx + 1;
  }
  int active = 0;
  for (int i = 0; i < static_cast<int>(chaps.size()); ++i) {
    if (chaps[i].pageIdx <= effectivePage) {
      active = i;
    }
  }
  outChapterIdx = active;
  outTotalChapters = static_cast<int>(chaps.size());
  if (active >= 0 && active < outTotalChapters) {
    outTitle = chaps[active].title;
  } else {
    outTitle = book.title;
  }
}

void BookStore::getBookTextStats(const BookItem& book, int64_t& outChars, int64_t& outWords) {
  if (book.charCount > 0) {
    outChars = book.charCount;
    outWords = book.wordCount;
    return;
  }
  outChars = 0;
  outWords = 0;
  for (const auto& p : book.pages) {
    if (!p.heading.empty()) {
      outChars += static_cast<int64_t>(utf8CharLength(p.heading));
      std::istringstream iss(p.heading);
      std::string w;
      while (iss >> w) outWords++;
    }
    for (const auto& para : p.paragraphs) {
      outChars += static_cast<int64_t>(utf8CharLength(para));
      std::istringstream iss(para);
      std::string w;
      while (iss >> w) outWords++;
    }
  }
}

std::string BookStore::formatFileSizeVi(int64_t bytes) {
  if (bytes <= 0) return "—";
  char buf[64];
  if (bytes < 1024) {
    std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(bytes));
    return buf;
  }
  if (bytes < 1024 * 1024) {
    std::snprintf(buf, sizeof(buf), "%.2f KB", bytes / 1024.0);
  } else if (bytes < 1024LL * 1024 * 1024) {
    std::snprintf(buf, sizeof(buf), "%.2f MB", bytes / (1024.0 * 1024.0));
  } else {
    std::snprintf(buf, sizeof(buf), "%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
  }
  std::string s(buf);
  for (char& c : s) {
    if (c == '.') c = ',';
  }
  return s;
}

std::string BookStore::formatReadingTimeVi(int64_t seconds) {
  int64_t sec = std::max<int64_t>(0, seconds);
  if (sec < 60) {
    return sec == 0 ? "Chưa đọc" : (std::to_string(sec) + " giây");
  }
  int64_t mins = sec / 60;
  int64_t hours = mins / 60;
  int64_t rem = mins % 60;
  if (hours == 0) return std::to_string(mins) + " phút";
  return std::to_string(hours) + " giờ " + std::to_string(rem) + " phút";
}

std::string BookStore::estimateRemainingTimeVi(const BookItem& book) {
  int remaining = std::max(0, book.totalPages - 1 - book.currentPage);
  if (remaining == 0) return "Đã đọc xong";

  int totalMins = 0;
  if (book.readingSeconds >= 60 && book.currentPage > 0) {
    double secsPerPage = std::max(12.0, std::min(180.0, static_cast<double>(book.readingSeconds) / book.currentPage));
    totalMins = std::max(1, static_cast<int>(std::llround((remaining * secsPerPage) / 60.0)));
  } else if (book.format == BookFormat::CBZ || book.format == BookFormat::PDF) {
    totalMins = std::max(1, static_cast<int>(std::llround((remaining * 32.0) / 60.0)));
  } else {
    int64_t chars = 0, words = 0;
    getBookTextStats(book, chars, words);
    if (words > 0 && book.totalPages > 0) {
      double remWords = (static_cast<double>(words) * remaining) / book.totalPages;
      totalMins = std::max(1, static_cast<int>(std::llround(remWords / 220.0)));
    } else {
      totalMins = std::max(1, remaining);
    }
  }
  int hours = totalMins / 60;
  int mins = totalMins % 60;
  if (hours == 0) return "Còn ~" + std::to_string(mins) + " phút";
  return "Còn ~" + std::to_string(hours) + " giờ " + std::to_string(mins) + " phút";
}

void BookStore::splitFileLocation(const std::string& filePath,
                                  std::string& outFileName,
                                  std::string& outDir) {
  size_t pos = filePath.find_last_of('/');
  if (pos == std::string::npos) {
    outFileName = filePath;
    outDir = "/";
  } else {
    outFileName = filePath.substr(pos + 1);
    outDir = (pos == 0) ? "/" : filePath.substr(0, pos);
  }
}

std::vector<FolderTab> BookStore::buildFolderTabs(const std::vector<BookItem>& books,
                                                  int& outFolderCount) {
  std::vector<FolderTab> tabs = {
    {"all", "Tất cả"},
    {"reading", "Đang đọc"},
    {"favorites", "★ Yêu thích"},
  };
  std::vector<FolderTab> dirTabs;
  std::set<std::string> seen;
  for (const auto& b : books) {
    if (seen.insert(b.folderId).second) {
      dirTabs.push_back({b.folderId, b.folderName});
    }
  }
  outFolderCount = static_cast<int>(dirTabs.size());
  tabs.insert(tabs.end(), dirTabs.begin(), dirTabs.end());
  return tabs;
}

} // namespace cozy
