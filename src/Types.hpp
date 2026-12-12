#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cozy {

// Exact inner 16:9 logical canvas dimensions matching web HandheldShell.tsx (812 x 456.75)
constexpr float LOGICAL_W = 812.0f;
constexpr float LOGICAL_H = 456.75f;

enum class HandheldButton {
  UP = 0,
  DOWN,
  LEFT,
  RIGHT,
  A,
  B,
  X,
  Y,
  L1,
  R1,
  L2,
  R2,
  R3,
  SELECT,
  START,
  COUNT
};

enum class LibraryViewMode {
  CoverFlow = 0,
  Ring,
  Cascade,
  Sphere,
  FanDeck,
  Spotlight,
  Bookshelf,
  Grid,
  COUNT
};

enum class LibrarySortMode {
  Default = 0,
  TitleAsc,
  TitleDesc,
  AuthorAsc,
  ProgressDesc,
  PagesDesc,
  PagesAsc,
  Format,
  Favorite,
  COUNT
};

enum class PageTurnMode {
  Curl = 0,
  Fade,
  Slide,
  Instant,
  COUNT
};

enum class ReaderTheme {
  Sepia = 0,
  Paper,
  Slate,
  Midnight,
  Matcha,
  COUNT
};

enum class BookFormat {
  EPUB = 0,
  CBZ,
  PDF,
  TXT
};

enum class FallbackMotif {
  River = 0,
  Sky,
  Crimson,
  Zen,
  Autumn
};

enum class SettingsTab { General = 0, Controls, About };
enum class GuideSubTab { Keys = 0, Copy };
enum class TocTab { Chapters = 0, Bookmarks };

struct ColorRGBA {
  uint8_t r = 255;
  uint8_t g = 255;
  uint8_t b = 255;
  uint8_t a = 255;
};

struct PageEdgeProfile {
  static constexpr int kSegs = 10;
  ColorRGBA top[kSegs]{};
  ColorRGBA bottom[kSegs]{};
  ColorRGBA left[kSegs]{};
  ColorRGBA right[kSegs]{};
  ColorRGBA avg{0x12, 0x16, 0x20, 255};
  bool valid = false;
};

struct PageCropBox {
  float x0 = 0.0f;
  float y0 = 0.0f;
  float x1 = 1.0f;
  float y1 = 1.0f;
  bool valid = false;
};

struct ThemePalette {
  const char* id;
  const char* name;
  ColorRGBA bg;
  ColorRGBA pageBg;
  ColorRGBA text;
  ColorRGBA muted;
  ColorRGBA gutter;
  ColorRGBA curlBack;
  bool isDark;
};

struct ViewModeInfo {
  LibraryViewMode mode;
  const char* id;
  const char* label;
  const char* shortLabel;
};

struct SortModeInfo {
  LibrarySortMode mode;
  const char* id;
  const char* label;
  const char* shortLabel;
};

struct FolderTab {
  std::string id;
  std::string label;
};

struct PdfMetaDetails {
  std::string subject;
  std::string keywords;
  std::string creator;
  std::string producer;
  std::string version;
  bool hasAny() const {
    return !subject.empty() || !keywords.empty() || !creator.empty() ||
           !producer.empty() || !version.empty();
  }
};

struct PdfOutlineItem {
  std::string title;
  int pageIdx = 0;
};

struct BookChapterEntry {
  std::string title;
  int pageIdx = 0;
  int pageCount = 1;
};

struct BookParaLine {
  std::vector<std::string> lines;
  bool continuesAfter = false;
  bool hasDropCap = false;
  std::string dropCapChar;
};

struct TextContentBlock {
  bool isImage = false;
  std::string text;
  std::string imageKey;
};

struct TextChapterSource {
  std::string chapterTitle;
  std::string heading;
  std::vector<std::string> paragraphs;
  std::vector<TextContentBlock> blocks;
};

struct BookPage {
  std::string chapter;
  std::string heading;
  std::vector<std::string> paragraphs;
  std::vector<BookParaLine> laidOutParas;
  size_t startCharOffset = 0;
  // For CBZ: "cbz:<bookId>:<idx>" ; PDF: "pdf:<bookId>:<idx>" ; EPUB: "epub:<bookId>:<idx>"
  std::string imageKey;
  bool isImagePage = false;
};

struct FallbackStyle {
  ColorRGBA bg;
  ColorRGBA accent;
  FallbackMotif motif = FallbackMotif::River;
};

struct BookItem {
  std::string id;
  std::string relPath;
  int64_t mtimeMs = 0;
  int64_t fileSize = 0;

  std::string title;
  std::string author;
  std::string folderId;
  std::string folderName;
  std::string filePath;
  BookFormat format = BookFormat::EPUB;

  std::string coverImagePath; // File path inside cache/thumbs/
  FallbackStyle fallbackStyle;
  ColorRGBA ambientColor{56, 189, 248, 72};
  ColorRGBA thumbAmbientColor{56, 189, 248, 84};
  bool hasThumbAmbient = false;
  std::string synopsis;

  int totalPages = 1;
  int currentPage = 0;
  bool hasOpened = false;
  int64_t lastOpenedAt = 0;
  int64_t readingSeconds = 0;
  bool favorite = false;
  std::vector<int> bookmarks;
  std::vector<size_t> bookmarkOffsets;

  std::vector<BookPage> pages;
  std::vector<TextChapterSource> textChapters;
  std::string textLayoutSig;
  size_t savedCharOffset = 0;
  bool hasSavedCharOffset = false;
  int savedTotalPages = 0;
  bool pagesLoaded = false;
  bool needsPdfMeta = false;

  int chapterCount = 1;
  int64_t wordCount = 0;
  int64_t charCount = 0;
  PdfMetaDetails pdfMeta;
  std::vector<PdfOutlineItem> pdfChapters;
};

struct AppSettings {
  bool sfxEnabled = true;
  float sfxVolume = 0.7f;
  bool showHints = true;
  bool libraryCoverAmbient = false;
  LibrarySortMode sortBy = LibrarySortMode::Default;
  PageTurnMode pageTurnMode = PageTurnMode::Curl;
  ReaderTheme readerTheme = ReaderTheme::Sepia;
  int fontSize = 16;
  float lineHeight = 1.65f;
  int brightness = 100;
  int warmth = 12;
  int uiBrightness = 100; // 60..160 (%)
  int uiTone = 0;         // -50..+50 (cool <-> neutral <-> warm)
  bool twoPageSpread = true;
  int rotation = 0; // 0, 90, 180, 270
  bool fontSerif = true;
  bool imageBgEdgeMatch = false;
  bool smartAutoCrop = false;
  bool showReaderStats = false;
};

struct BatteryInfo {
  int level = 88;
  bool charging = false;
};

struct SystemStats {
  int cpuPct = 0;
  int ramUsedMb = 0;
  int ramTotalMb = 0;
  int tempC = 0;
  int uiFps = 60;
  int screenHz = 60;
  bool hasCpu = false;
  bool hasMem = false;
  bool hasTemp = false;
};

inline const ThemePalette& getThemePalette(ReaderTheme t) {
  static const ThemePalette palettes[5] = {
    {
      "sepia", "Giấy cũ",
      {0xe5, 0xda, 0xc3, 255}, {0xf6, 0xee, 0xdb, 255},
      {0x36, 0x29, 0x1b, 255}, {0x7c, 0x68, 0x52, 255},
      {85, 60, 35, 36}, {0xef, 0xe2, 0xc6, 255}, false
    },
    {
      "paper", "Trắng sáng",
      {0xe8, 0xea, 0xee, 255}, {0xfb, 0xfb, 0xfc, 255},
      {0x18, 0x1c, 0x23, 255}, {0x64, 0x74, 0x8b, 255},
      {15, 23, 42, 26}, {0xf1, 0xf5, 0xf9, 255}, false
    },
    {
      "slate", "Ban đêm",
      {0x15, 0x1a, 0x23, 255}, {0x1c, 0x22, 0x2e, 255},
      {0xdb, 0xe2, 0xec, 255}, {0x88, 0x96, 0xab, 255},
      {0, 0, 0, 97}, {0x26, 0x2f, 0x40, 255}, true
    },
    {
      "midnight", "Đen tuyền",
      {0x04, 0x05, 0x08, 255}, {0x09, 0x0b, 0x10, 255},
      {0xc8, 0xd0, 0xdc, 255}, {0x69, 0x75, 0x86, 255},
      {255, 255, 255, 16}, {0x15, 0x19, 0x23, 255}, true
    },
    {
      "matcha", "Rừng thông",
      {0xd7, 0xe4, 0xd4, 255}, {0xe8, 0xf1, 0xe5, 255},
      {0x1f, 0x31, 0x21, 255}, {0x57, 0x70, 0x59, 255},
      {25, 50, 30, 31}, {0xdc, 0xea, 0xd8, 255}, false
    },
  };
  int idx = static_cast<int>(t);
  if (idx < 0 || idx >= 5) idx = 0;
  return palettes[idx];
}

inline const ViewModeInfo* getViewModes() {
  static const ViewModeInfo modes[8] = {
    {LibraryViewMode::CoverFlow, "coverflow", "3D Cánh Quạt", "Cánh Quạt"},
    {LibraryViewMode::Ring,      "ring",      "3D Vòng Tròn", "Vòng Tròn"},
    {LibraryViewMode::Cascade,   "cascade",   "3D Xếp Lớp",   "Xếp Lớp"},
    {LibraryViewMode::Sphere,    "sphere",    "3D Quả Cầu",   "Quả Cầu"},
    {LibraryViewMode::FanDeck,   "fandeck",   "3D Xòe Bài",   "Xòe Bài"},
    {LibraryViewMode::Spotlight, "spotlight", "3D Tiêu Điểm", "Tiêu Điểm"},
    {LibraryViewMode::Bookshelf, "bookshelf", "Kệ Sách",      "Kệ Sách"},
    {LibraryViewMode::Grid,      "grid",      "Lưới Thẻ",     "Lưới"},
  };
  return modes;
}

inline const SortModeInfo* getSortModes() {
  static const SortModeInfo modes[9] = {
    {LibrarySortMode::Default,      "default",       "Mặc định (Thứ tự thư mục)", "Mặc định"},
    {LibrarySortMode::TitleAsc,     "title_asc",     "Tên sách (A → Z)",          "Tên A–Z"},
    {LibrarySortMode::TitleDesc,    "title_desc",    "Tên sách (Z → A)",          "Tên Z–A"},
    {LibrarySortMode::AuthorAsc,    "author_asc",    "Tác giả (A → Z)",           "Tác giả"},
    {LibrarySortMode::ProgressDesc, "progress_desc", "Tiến trình đọc (Nhiều → Ít)", "Đang đọc %"},
    {LibrarySortMode::PagesDesc,    "pages_desc",    "Số lượng trang (Dài → Ngắn)", "Nhiều trang"},
    {LibrarySortMode::PagesAsc,     "pages_asc",     "Số lượng trang (Ngắn → Dài)", "Ít trang"},
    {LibrarySortMode::Format,       "format",        "Loại sách (EPUB / CBZ / PDF)", "Loại file"},
    {LibrarySortMode::Favorite,     "favorite",      "Yêu thích lên đầu",         "★ Yêu thích"},
  };
  return modes;
}

inline const char* formatLabel(BookFormat fmt) {
  switch (fmt) {
    case BookFormat::EPUB: return "EPUB";
    case BookFormat::CBZ:  return "CBZ";
    case BookFormat::PDF:  return "PDF";
    case BookFormat::TXT:  return "TXT";
  }
  return "TXT";
}

inline const char* pageTurnLabel(PageTurnMode m) {
  switch (m) {
    case PageTurnMode::Curl:    return "Cong 3D";
    case PageTurnMode::Fade:    return "Mờ dần";
    case PageTurnMode::Slide:   return "Trượt mượt";
    case PageTurnMode::Instant: return "Tức thì";
    default: return "Cong 3D";
  }
}

} // namespace cozy
