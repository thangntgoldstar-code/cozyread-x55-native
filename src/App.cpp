#include "App.hpp"
#include "Search.hpp"

#include <GLES2/gl2.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>

namespace fs = std::filesystem;

namespace cozy {

namespace {

int64_t nowEpochMs() {
  return static_cast<int64_t>(std::time(nullptr)) * 1000LL;
}

std::string currentClockHHMM() {
  std::time_t t = std::time(nullptr);
  std::tm tmLocal{};
  localtime_r(&t, &tmLocal);
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min);
  return std::string(buf);
}

constexpr PageTurnMode kPageTurnModes[4] = {
  PageTurnMode::Curl,
  PageTurnMode::Fade,
  PageTurnMode::Slide,
  PageTurnMode::Instant,
};

constexpr ReaderTheme kReaderThemes[5] = {
  ReaderTheme::Sepia,
  ReaderTheme::Paper,
  ReaderTheme::Slate,
  ReaderTheme::Midnight,
  ReaderTheme::Matcha,
};

constexpr int kRotations[4] = {0, 90, 180, 270};
constexpr float kZoomLevels[5] = {1.0f, 1.25f, 1.5f, 2.0f, 3.0f};

int anchorSpreadPage(int idx, int total, bool twoPageSpread) {
  int maxPage = std::max(0, total - 1);
  int clamped = std::clamp(idx, 0, maxPage);
  if (!twoPageSpread || clamped <= 0) return clamped;
  return ((clamped - 1) / 2) * 2 + 1;
}

} // namespace

App::~App() {
  shutdown();
}

bool App::init(const std::string& portDir, const std::string& booksDir) {
  std::string fontsDir = portDir + "/assets/fonts";
  std::error_code ec;
  if (!fs::exists(fontsDir, ec)) {
    fontsDir = "assets/fonts";
  }

  if (!gfx_.init(fontsDir)) {
    return false;
  }

  store_.init(portDir, booksDir);
  sfx_.init();

  bool firstScan = false;
  PersistedStateBundle bundle = store_.loadInitial(books_, folderTabs_, firstScan);

  if (bundle.hasSaved) {
    settings_ = bundle.settings;
    activeFolder_ = bundle.activeFolder;
    viewMode_ = bundle.viewMode;
    selectedIndex_ = bundle.selectedIndex;
    sphereTilt_ = bundle.sphereTilt;
    showReaderHud_ = bundle.showReaderHud;
  }

  bool folderFound = false;
  for (const auto& f : folderTabs_) {
    if (f.id == activeFolder_) {
      folderFound = true;
      break;
    }
  }
  if (!folderFound) activeFolder_ = "all";

  sfx_.configure(settings_.sfxEnabled, settings_.sfxVolume);

  filteredDirty_ = true;
  rebuildFilteredBooks();
  clampIndices();

  preloadAssets();
  refreshClockAndBattery();

  if (bundle.hasSaved && !bundle.activeBookId.empty()) {
    if (BookItem* ab = findBookById(bundle.activeBookId)) {
      openBook(*ab, true, bundle.showReaderHud);
    }
  }

  if (firstScan && books_.empty()) {
    showToast("Chưa có sách · Xem Cài đặt → Hướng dẫn copy sách", 4.0f);
  }

  BookStore::readSystemStats(sysStats_);
  frameDirty_ = true;
  interactionBurstSec_ = 0.6f;

  return true;
}

void App::shutdown() {
  wakeCallback_ = nullptr;
  store_.setWakeCallback(nullptr);

  if (rescanThread_.joinable()) {
    rescanThread_.join();
  }

  if (!activeBookId_.empty() && readingAccumSec_ >= 1.0f) {
    if (BookItem* ab = findBookById(activeBookId_)) {
      ab->readingSeconds += static_cast<int64_t>(readingAccumSec_);
      readingAccumSec_ = 0.0f;
    }
  }

  saveDirty_ = false;
  store_.saveState(buildStateBundle(), books_);

  readerView_.shutdown(gfx_);
  sfx_.shutdown();
  gfx_.shutdown();
  store_.shutdown();
}

void App::setWorkerWakeCallback(std::function<void()> cb) {
  wakeCallback_ = std::move(cb);
  store_.setWakeCallback(wakeCallback_);
}

void App::onViewportResized(int fbW, int fbH) {
  gfx_.setViewportSize(fbW, fbH);
  markNeedsRender(0.25f);
}

void App::setDisplayRefreshHz(int hz) {
  int safeHz = (hz > 0 && hz <= 240) ? hz : 60;
  if (sysStats_.screenHz != safeHz) {
    sysStats_.screenHz = safeHz;
    frameDirty_ = true;
  }
}

void App::setMeasuredUiFps(int fps) {
  int safeFps = std::clamp(fps, 0, 240);
  if (sysStats_.uiFps != safeFps) {
    sysStats_.uiFps = safeFps;
    bool telemetryVisible = isInReader() ? settings_.showReaderStats : settings_.showHints;
    if (telemetryVisible) {
      frameDirty_ = true;
    }
  }
}

void App::markNeedsRender(float burstSec) {
  frameDirty_ = true;
  if (burstSec > interactionBurstSec_) {
    interactionBurstSec_ = burstSec;
  }
  if (interactionBurstSec_ > 0.0f) {
    burstArmed_ = true;
  }
}

bool App::needsContinuousRender() const {
  if (interactionBurstSec_ > 0.0f) return true;
  if (toastTimer_ > 0.0f) return true;
  if (bookOpenAnimActive_) return true;
  if (pendingTrigActive_) return true;
  if (isRescanning_.load()) return true;
  if (modals_.isAnimating(settingsOpen_, isRescanning_.load())) return true;
  if (isInReader()) {
    return readerView_.isAnimating();
  }
  return libraryView_.isAnimating();
}

int App::recommendedWaitMs() const {
  if (frameDirty_ || needsContinuousRender()) return 0;
  if (!isInReader() && !battery_.charging && battery_.level <= 15) {
    return 100; // gentle 10Hz pulse only when low battery warning is shown
  }
  bool telemetryVisible = isInReader() ? settings_.showReaderStats : settings_.showHints;
  if (telemetryVisible) {
    return 450; // ~2Hz telemetry update while idle
  }
  return 1000; // 1Hz idle clock check, 0 GPU swaps when static
}

BookItem* App::findBookById(const std::string& id) {
  if (id.empty()) return nullptr;
  for (auto& b : books_) {
    if (b.id == id) return &b;
  }
  return nullptr;
}

const BookItem* App::findBookById(const std::string& id) const {
  if (id.empty()) return nullptr;
  for (const auto& b : books_) {
    if (b.id == id) return &b;
  }
  return nullptr;
}

void App::rebuildFilteredBooks(bool preserveFocus) {
  std::string focusId;
  if (!pendingFocusBookId_.empty()) {
    focusId = std::move(pendingFocusBookId_);
    pendingFocusBookId_.clear();
  } else if (preserveFocus && !filteredBooks_.empty()) {
    int safeIdx = std::clamp(selectedIndex_, 0, static_cast<int>(filteredBooks_.size()) - 1);
    focusId = filteredBooks_[safeIdx].id;
  }

  filteredBooks_.clear();
  for (const auto& b : books_) {
    bool match = false;
    if (activeFolder_ == "all") {
      match = true;
    } else if (activeFolder_ == "reading") {
      match = b.hasOpened || b.currentPage > 0;
    } else if (activeFolder_ == "favorites") {
      match = b.favorite;
    } else {
      match = (b.folderId == activeFolder_);
    }
    if (match) filteredBooks_.push_back(b);
  }

  switch (settings_.sortBy) {
    case LibrarySortMode::TitleAsc:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        return compareVi(a.title, b.title) < 0;
      });
      break;
    case LibrarySortMode::TitleDesc:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        return compareVi(a.title, b.title) > 0;
      });
      break;
    case LibrarySortMode::AuthorAsc:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        int c = compareVi(a.author, b.author);
        return c != 0 ? (c < 0) : (compareVi(a.title, b.title) < 0);
      });
      break;
    case LibrarySortMode::ProgressDesc:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        double pctA = a.currentPage > 0 ? static_cast<double>(a.currentPage + 1) / std::max(1, a.totalPages) : 0.0;
        double pctB = b.currentPage > 0 ? static_cast<double>(b.currentPage + 1) / std::max(1, b.totalPages) : 0.0;
        if (pctA != pctB) return pctA > pctB;
        if (a.currentPage != b.currentPage) return a.currentPage > b.currentPage;
        return compareVi(a.title, b.title) < 0;
      });
      break;
    case LibrarySortMode::PagesDesc:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        if (a.totalPages != b.totalPages) return a.totalPages > b.totalPages;
        return compareVi(a.title, b.title) < 0;
      });
      break;
    case LibrarySortMode::PagesAsc:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        if (a.totalPages != b.totalPages) return a.totalPages < b.totalPages;
        return compareVi(a.title, b.title) < 0;
      });
      break;
    case LibrarySortMode::Format:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        int c = std::string(formatLabel(a.format)).compare(formatLabel(b.format));
        return c != 0 ? (c < 0) : (compareVi(a.title, b.title) < 0);
      });
      break;
    case LibrarySortMode::Favorite:
      std::sort(filteredBooks_.begin(), filteredBooks_.end(), [](const BookItem& a, const BookItem& b) {
        if (a.favorite != b.favorite) return a.favorite > b.favorite;
        return compareVi(a.title, b.title) < 0;
      });
      break;
    case LibrarySortMode::Default:
    default:
      break;
  }

  if (!focusId.empty()) {
    for (int i = 0; i < static_cast<int>(filteredBooks_.size()); ++i) {
      if (filteredBooks_[i].id == focusId) {
        selectedIndex_ = i;
        break;
      }
    }
  }
  filteredDirty_ = false;
  clampIndices();
}

void App::rebuildSearchResults() {
  searchResults_.clear();
  const auto& pool = filteredBooks_.empty() ? books_ : filteredBooks_;
  for (const auto& b : pool) {
    if (matchesBookSearch(b, searchQuery_)) {
      searchResults_.push_back(&b);
    }
  }
  if (searchResults_.empty()) searchResultIdx_ = 0;
  else searchResultIdx_ = std::clamp(searchResultIdx_, 0, static_cast<int>(searchResults_.size()) - 1);
}

void App::clampIndices() {
  if (filteredBooks_.empty()) {
    selectedIndex_ = 0;
  } else {
    selectedIndex_ = std::clamp(selectedIndex_, 0, static_cast<int>(filteredBooks_.size()) - 1);
  }
}

void App::preloadAssets() {
  int n = static_cast<int>(filteredBooks_.size());
  if (n > 0) {
    int safeIdx = std::clamp(selectedIndex_, 0, n - 1);
    for (int d = 0; d <= 12; ++d) {
      int idxs[2] = {(safeIdx + d) % n, (safeIdx - d + n) % n};
      for (int idx : idxs) {
        const auto& b = filteredBooks_[idx];
        if (!b.coverImagePath.empty()) {
          std::string k = "thumb:" + b.id;
          if (gfx_.getImageHandle(k) <= 0) store_.requestImageDecode(k, 420);
        }
      }
    }
  }
  for (const auto& b : books_) {
    if (!b.coverImagePath.empty()) {
      std::string k = "thumb:" + b.id;
      if (gfx_.getImageHandle(k) <= 0) store_.requestImageDecode(k, 420);
    }
  }
}

void App::requestVisibleBookThumbs() {
  int n = static_cast<int>(filteredBooks_.size());
  if (n <= 0) return;
  int safeIdx = std::clamp(selectedIndex_, 0, n - 1);
  for (int d = -6; d <= 6; ++d) {
    int idx = (safeIdx + d + n) % n;
    const auto& b = filteredBooks_[idx];
    if (!b.coverImagePath.empty()) {
      std::string k = "thumb:" + b.id;
      if (gfx_.getImageHandle(k) <= 0) store_.requestImageDecode(k, 420);
    }
  }
}

void App::prefetchReaderPages(const BookItem& book) {
  if (book.format != BookFormat::CBZ &&
      book.format != BookFormat::PDF &&
      book.format != BookFormat::EPUB) {
    return;
  }
  int total = static_cast<int>(book.pages.size());
  if (total <= 0) return;
  int targetW = (book.format == BookFormat::PDF) ? BookStore::READER_PDF_TARGET_W
                                                 : BookStore::READER_CBZ_TARGET_W;
  // requestImageDecode uses push_front, so push lowest priority first -> 0, 1, 2, 3 decode first
  const int forwardOrder[8] = {-2, -1, 5, 4, 3, 2, 1, 0};
  const int backwardOrder[7] = {4, 3, 2, -2, -1, 1, 0};
  if (turnNext_) {
    for (int off : forwardOrder) {
      int p = book.currentPage + off;
      if (p >= 0 && p < total && book.pages[p].isImagePage && !book.pages[p].imageKey.empty()) {
        if (gfx_.getImageHandle(book.pages[p].imageKey) <= 0) {
          store_.requestImageDecode(book.pages[p].imageKey, targetW);
        }
      }
    }
  } else {
    for (int off : backwardOrder) {
      int p = book.currentPage + off;
      if (p >= 0 && p < total && book.pages[p].isImagePage && !book.pages[p].imageKey.empty()) {
        if (gfx_.getImageHandle(book.pages[p].imageKey) <= 0) {
          store_.requestImageDecode(book.pages[p].imageKey, targetW);
        }
      }
    }
  }
}

void App::showToast(const std::string& msg, float durationSec) {
  toastText_ = msg;
  toastTimer_ = durationSec;
  if (toastTimer_ > 0.0f) {
    toastArmed_ = true;
  }
}

PersistedStateBundle App::buildStateBundle() const {
  PersistedStateBundle b;
  b.settings = settings_;
  b.activeFolder = activeFolder_;
  b.viewMode = viewMode_;
  b.selectedIndex = selectedIndex_;
  b.activeBookId = activeBookId_;
  b.sphereTilt = sphereTilt_;
  b.showReaderHud = showReaderHud_;
  b.hasSaved = true;
  return b;
}

void App::markDirtySave(bool immediate) {
  if (immediate) {
    saveDirty_ = false;
    store_.saveState(buildStateBundle(), books_);
  } else {
    saveDirty_ = true;
    saveDebounceSec_ = 0.35f;
  }
}

void App::refreshClockAndBattery() {
  clockText_ = currentClockHHMM();
  battery_ = BookStore::readBatterySysfs();
}

void App::getPanBounds(float zoom, int rotation, bool showHud, float& outMaxX, float& outMaxY) {
  if (zoom <= 1.01f) {
    outMaxX = 0.0f;
    outMaxY = 0.0f;
    return;
  }
  bool isPortrait = (rotation == 90 || rotation == 270);
  float spreadW = isPortrait ? LOGICAL_H : LOGICAL_W;
  float virtualH = isPortrait ? LOGICAL_W : LOGICAL_H;
  float spreadH = std::max(40.0f, virtualH - (showHud ? 84.0f : 0.0f));
  constexpr float kEdgeMargin = 10.0f;
  outMaxX = std::max(0.0f, std::round(((zoom - 1.0f) * 0.5f) * spreadW + kEdgeMargin));
  outMaxY = std::max(0.0f, std::round(((zoom - 1.0f) * 0.5f) * spreadH + kEdgeMargin));
}

HandheldButton App::remapReaderDirection(HandheldButton btn, int rotation) {
  if (rotation == 0) return btn;
  if (rotation == 90) {
    if (btn == HandheldButton::UP) return HandheldButton::LEFT;
    if (btn == HandheldButton::DOWN) return HandheldButton::RIGHT;
    if (btn == HandheldButton::LEFT) return HandheldButton::DOWN;
    if (btn == HandheldButton::RIGHT) return HandheldButton::UP;
  } else if (rotation == 180) {
    if (btn == HandheldButton::UP) return HandheldButton::DOWN;
    if (btn == HandheldButton::DOWN) return HandheldButton::UP;
    if (btn == HandheldButton::LEFT) return HandheldButton::RIGHT;
    if (btn == HandheldButton::RIGHT) return HandheldButton::LEFT;
  } else if (rotation == 270) {
    if (btn == HandheldButton::UP) return HandheldButton::RIGHT;
    if (btn == HandheldButton::DOWN) return HandheldButton::LEFT;
    if (btn == HandheldButton::LEFT) return HandheldButton::UP;
    if (btn == HandheldButton::RIGHT) return HandheldButton::DOWN;
  }
  return btn;
}

HandheldButton App::remapMenuDirection(HandheldButton btn, int rotation) {
  if (rotation == 0) return btn;
  if (rotation == 90) {
    if (btn == HandheldButton::LEFT) return HandheldButton::DOWN;
    if (btn == HandheldButton::RIGHT) return HandheldButton::UP;
    if (btn == HandheldButton::UP) return HandheldButton::LEFT;
    if (btn == HandheldButton::DOWN) return HandheldButton::RIGHT;
  } else if (rotation == 180) {
    if (btn == HandheldButton::UP) return HandheldButton::DOWN;
    if (btn == HandheldButton::DOWN) return HandheldButton::UP;
    if (btn == HandheldButton::LEFT) return HandheldButton::RIGHT;
    if (btn == HandheldButton::RIGHT) return HandheldButton::LEFT;
  } else if (rotation == 270) {
    if (btn == HandheldButton::RIGHT) return HandheldButton::DOWN;
    if (btn == HandheldButton::LEFT) return HandheldButton::UP;
    if (btn == HandheldButton::UP) return HandheldButton::RIGHT;
    if (btn == HandheldButton::DOWN) return HandheldButton::LEFT;
  }
  return btn;
}

void App::selectFolder(const std::string& folderId) {
  sfx_.playFolderSwitch();
  activeFolder_ = folderId;
  selectedIndex_ = 0;
  pendingFocusBookId_.clear();
  filteredDirty_ = true;
  rebuildFilteredBooks(false);
  requestVisibleBookThumbs();
  markDirtySave();
}

void App::selectViewMode(LibraryViewMode mode) {
  sfx_.playToggle();
  viewMode_ = mode;
  markDirtySave();
}

void App::openBook(BookItem& book, bool silent, bool preserveHud) {
  if (!book.pagesLoaded || book.pages.empty()) {
    store_.loadBookPages(book);
  }

  bool nextShowHud = preserveHud ? showReaderHud_ : false;
  if (book.format == BookFormat::EPUB || book.format == BookFormat::TXT) {
    gfx_.reflowTextBook(book, settings_, nextShowHud);
  }

  book.hasOpened = true;
  book.lastOpenedAt = nowEpochMs();
  if (!book.pages.empty()) {
    book.currentPage = anchorSpreadPage(book.currentPage,
                                        static_cast<int>(book.pages.size()),
                                        settings_.twoPageSpread);
    if ((book.format == BookFormat::EPUB || book.format == BookFormat::TXT) &&
        !book.hasSavedCharOffset) {
      book.savedCharOffset = book.pages[book.currentPage].startCharOffset;
      book.hasSavedCharOffset = true;
    }
  } else if (book.totalPages > 0) {
    book.currentPage = anchorSpreadPage(book.currentPage,
                                        book.totalPages,
                                        settings_.twoPageSpread);
  }

  if (!silent) {
    sfx_.playOpenBook();
    bookOpenAnimActive_ = true;
    bookOpenAnimBook_ = book;
    bookOpenAnimElapsed_ = 0.0f;
  } else {
    bookOpenAnimActive_ = false;
  }

  infoBookId_.clear();
  settingsOpen_ = false;
  searchOpen_ = false;
  exitConfirmOpen_ = false;

  activeBookId_ = book.id;
  showReaderHud_ = nextShowHud;
  quickMenuOpen_ = false;
  tocOpen_ = false;
  zoomLevel_ = 1.0f;
  panX_ = 0.0f;
  panY_ = 0.0f;
  turnAnimKey_ = 0;
  turnFromPage_ = book.currentPage;
  toastText_.clear();
  toastTimer_ = 0.0f;
  readingAccumSec_ = 0.0f;
  tocIndex_ = std::min(book.currentPage, std::max(0, static_cast<int>(book.pages.size()) - 1));

  readerView_.invalidateSpreadCache();
  prefetchReaderPages(book);
  filteredDirty_ = true;
  markDirtySave();
}

void App::closeBook() {
  sfx_.playCloseBook();
  pendingTrigActive_ = false;

  if (!activeBookId_.empty()) {
    pendingFocusBookId_ = activeBookId_;
    if (BookItem* ab = findBookById(activeBookId_)) {
      int add = std::min(60, std::max(0, static_cast<int>(readingAccumSec_)));
      if (add > 0) ab->readingSeconds += add;
    }
    store_.closeBookResources(activeBookId_);
    gfx_.invalidateBookImages(activeBookId_);
  }
  readingAccumSec_ = 0.0f;
  bookOpenAnimActive_ = false;
  activeBookId_.clear();
  showReaderHud_ = false;
  quickMenuOpen_ = false;
  tocOpen_ = false;
  zoomLevel_ = 1.0f;
  panX_ = 0.0f;
  panY_ = 0.0f;
  toastText_.clear();
  toastTimer_ = 0.0f;
  filteredDirty_ = true;
  markDirtySave(true);
}

void App::restartBookFromBeginning(BookItem& book) {
  book.currentPage = 0;
  book.savedCharOffset = 0;
  book.hasSavedCharOffset = (book.format == BookFormat::EPUB || book.format == BookFormat::TXT);
  book.hasOpened = true;
  book.lastOpenedAt = nowEpochMs();
  openBook(book);
}

void App::reflowActiveTextBook() {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;
  if (gfx_.reflowTextBook(*ab, settings_, showReaderHud_)) {
    ab->currentPage = anchorSpreadPage(ab->currentPage,
                                       static_cast<int>(ab->pages.size()),
                                       settings_.twoPageSpread);
    if (!ab->pages.empty() && ab->currentPage < static_cast<int>(ab->pages.size()) &&
        (ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT) &&
        !ab->hasSavedCharOffset) {
      ab->savedCharOffset = ab->pages[ab->currentPage].startCharOffset;
      ab->hasSavedCharOffset = true;
    }
    readerView_.invalidateSpreadCache(true);
    if (tocOpen_) {
      if (tocTab_ == TocTab::Chapters) {
        int cIdx = 0, cTot = 0;
        std::string cTitle;
        BookStore::getCurrentChapterInfo(*ab, cIdx, cTot, cTitle, settings_.twoPageSpread);
        tocIndex_ = cIdx;
      } else {
        std::vector<int> bms = ab->bookmarks;
        std::sort(bms.begin(), bms.end());
        bms.erase(std::unique(bms.begin(), bms.end()), bms.end());
        tocIndex_ = std::max(0, std::min(tocIndex_, static_cast<int>(bms.size()) - 1));
      }
    }
    filteredDirty_ = true;
    markNeedsRender(0.25f);
  }
}

void App::turnPage(bool next) {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;
  int total = static_cast<int>(ab->pages.size());
  int maxPage = std::max(0, total - 1);
  int cur = anchorSpreadPage(ab->currentPage, total, settings_.twoPageSpread);
  int nextPage = cur;

  if (settings_.twoPageSpread && total > 1) {
    if (next) {
      if (cur == 0) {
        nextPage = 1;
      } else {
        int candidate = cur + 2;
        nextPage = (candidate < total) ? candidate : cur;
      }
    } else {
      if (cur == 0) {
        nextPage = 0;
      } else if (cur == 1) {
        nextPage = 0;
      } else {
        nextPage = std::max(1, cur - 2);
      }
    }
  } else {
    nextPage = next ? std::min(maxPage, ab->currentPage + 1)
                    : std::max(0, ab->currentPage - 1);
  }

  if (nextPage == ab->currentPage) {
    showToast(next ? "Đã tới trang cuối" : "Đang ở trang đầu");
    return;
  }

  sfx_.playPageTurn(next);
  turnFromPage_ = ab->currentPage;
  turnNext_ = next;
  turnAnimKey_++;
  panX_ = 0.0f;
  panY_ = 0.0f;
  ab->currentPage = nextPage;
  ab->hasOpened = true;
  if (!ab->pages.empty() && ab->currentPage < static_cast<int>(ab->pages.size()) &&
      (ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT)) {
    ab->savedCharOffset = ab->pages[ab->currentPage].startCharOffset;
    ab->hasSavedCharOffset = true;
  }

  readerView_.invalidateSpreadCache();
  prefetchReaderPages(*ab);
  filteredDirty_ = true;
  markDirtySave();
}

void App::jumpToPage(int pageIdx, const std::string& customToast) {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;
  int total = static_cast<int>(ab->pages.size());
  int clamped = anchorSpreadPage(pageIdx, total, settings_.twoPageSpread);
  if (clamped != ab->currentPage) {
    bool isNext = clamped >= ab->currentPage;
    sfx_.playPageTurn(isNext);
    turnFromPage_ = ab->currentPage;
    turnNext_ = isNext;
    turnAnimKey_++;
    panX_ = 0.0f;
    panY_ = 0.0f;
    ab->currentPage = clamped;
    ab->hasOpened = true;
    if (!ab->pages.empty() && ab->currentPage < static_cast<int>(ab->pages.size()) &&
        (ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT)) {
      ab->savedCharOffset = ab->pages[ab->currentPage].startCharOffset;
      ab->hasSavedCharOffset = true;
    }
    readerView_.invalidateSpreadCache();
    prefetchReaderPages(*ab);
    filteredDirty_ = true;
    markDirtySave();
  }
  if (!customToast.empty()) showToast(customToast);
}

void App::jumpChapter(bool next) {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;

  auto chaps = BookStore::getBookChapters(*ab);
  if (chaps.empty()) return;

  int total = std::max(1, std::max(ab->totalPages, static_cast<int>(ab->pages.size())));
  int curAnchored = anchorSpreadPage(ab->currentPage, total, settings_.twoPageSpread);
  int curChapIdx = 0, totalChaps = 0;
  std::string curTitle;
  BookStore::getCurrentChapterInfo(*ab, curChapIdx, totalChaps, curTitle, settings_.twoPageSpread);

  if (next) {
    int targetIdx = -1;
    for (int i = curChapIdx + 1; i < static_cast<int>(chaps.size()); ++i) {
      int candidateAnchor = anchorSpreadPage(chaps[i].pageIdx, total, settings_.twoPageSpread);
      if (candidateAnchor > curAnchored) {
        targetIdx = i;
        break;
      }
    }
    if (targetIdx >= 0) {
      jumpToPage(chaps[targetIdx].pageIdx, chaps[targetIdx].title);
    } else {
      showToast("Đang ở chương cuối");
    }
  } else {
    int targetIdx = -1;
    for (int i = curChapIdx - 1; i >= 0; --i) {
      int candidateAnchor = anchorSpreadPage(chaps[i].pageIdx, total, settings_.twoPageSpread);
      if (candidateAnchor < curAnchored) {
        targetIdx = i;
        break;
      }
    }
    if (targetIdx >= 0) {
      while (targetIdx > 0 && chaps[targetIdx - 1].pageIdx == chaps[targetIdx].pageIdx) {
        --targetIdx;
      }
      jumpToPage(chaps[targetIdx].pageIdx, chaps[targetIdx].title);
    } else if (ab->currentPage > 0) {
      jumpToPage(0, chaps[0].title);
    } else {
      showToast("Đang ở chương đầu");
    }
  }
}

void App::scrubByPercent(bool forward) {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;
  int total = std::max(1, static_cast<int>(ab->pages.size()));
  int stepPages = std::max(1, static_cast<int>(std::llround(total * 0.1)));
  int targetRaw = forward ? std::min(total - 1, ab->currentPage + stepPages)
                          : std::max(0, ab->currentPage - stepPages);
  int target = anchorSpreadPage(targetRaw, total, settings_.twoPageSpread);
  if (settings_.twoPageSpread && target == ab->currentPage && targetRaw != ab->currentPage) {
    if (forward && ab->currentPage > 0 && ab->currentPage + 2 < total) {
      target = ab->currentPage + 2;
    } else if (!forward && ab->currentPage == 1) {
      target = 0;
    } else if (!forward && ab->currentPage > 1) {
      target = std::max(1, ab->currentPage - 2);
    }
  }
  int endPage = (settings_.twoPageSpread && target > 0 && target + 1 < total) ? (target + 1) : target;
  int pct = static_cast<int>(std::llround(((endPage + 1) / static_cast<double>(total)) * 100.0));
  std::string pageLabel = (endPage > target)
                              ? (std::to_string(target + 1) + "-" + std::to_string(endPage + 1))
                              : std::to_string(target + 1);
  jumpToPage(target, "Tua nhanh: " + std::to_string(pct) + "% (Trang " +
                         pageLabel + "/" + std::to_string(total) + ")");
}

void App::toggleBookmark() {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;
  sfx_.playBookmark();
  int total = static_cast<int>(ab->pages.size());
  int cur = std::clamp(ab->currentPage, 0, std::max(0, total - 1));
  bool isTextBook = (ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT);
  bool twoUp = settings_.twoPageSpread && cur > 0 && (cur + 1 < total);
  auto it = std::find(ab->bookmarks.begin(), ab->bookmarks.end(), cur);
  auto it2 = twoUp ? std::find(ab->bookmarks.begin(), ab->bookmarks.end(), cur + 1)
                   : ab->bookmarks.end();
  if (it != ab->bookmarks.end() || it2 != ab->bookmarks.end()) {
    ab->bookmarks.erase(std::remove(ab->bookmarks.begin(), ab->bookmarks.end(), cur),
                        ab->bookmarks.end());
    if (twoUp) {
      ab->bookmarks.erase(std::remove(ab->bookmarks.begin(), ab->bookmarks.end(), cur + 1),
                          ab->bookmarks.end());
    }
    if (isTextBook && !ab->pages.empty()) {
      ab->bookmarkOffsets.erase(
          std::remove_if(ab->bookmarkOffsets.begin(), ab->bookmarkOffsets.end(),
                         [&](size_t off) {
                           int p = Gfx::pageForCharOffset(ab->pages, off);
                           return p == cur || (twoUp && p == cur + 1);
                         }),
          ab->bookmarkOffsets.end());
    }
    showToast("Đã gỡ đánh dấu trang");
  } else {
    ab->bookmarks.push_back(cur);
    std::sort(ab->bookmarks.begin(), ab->bookmarks.end());
    ab->bookmarks.erase(std::unique(ab->bookmarks.begin(), ab->bookmarks.end()), ab->bookmarks.end());
    if (isTextBook && !ab->pages.empty()) {
      ab->bookmarkOffsets.push_back(ab->pages[cur].startCharOffset);
      std::sort(ab->bookmarkOffsets.begin(), ab->bookmarkOffsets.end());
      ab->bookmarkOffsets.erase(std::unique(ab->bookmarkOffsets.begin(), ab->bookmarkOffsets.end()),
                                ab->bookmarkOffsets.end());
    }
    showToast("Đã đánh dấu trang hiện tại");
  }
  filteredDirty_ = true;
  markDirtySave();
}

void App::removeBookmarkPage(int pageIdx) {
  BookItem* ab = findBookById(activeBookId_);
  if (!ab) return;
  sfx_.playBookmark();
  ab->bookmarks.erase(std::remove(ab->bookmarks.begin(), ab->bookmarks.end(), pageIdx),
                      ab->bookmarks.end());
  if ((ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT) && !ab->pages.empty()) {
    ab->bookmarkOffsets.erase(
        std::remove_if(ab->bookmarkOffsets.begin(), ab->bookmarkOffsets.end(),
                       [&](size_t off) {
                         return Gfx::pageForCharOffset(ab->pages, off) == pageIdx;
                       }),
        ab->bookmarkOffsets.end());
  }
  std::vector<int> uniqueBms = ab->bookmarks;
  std::sort(uniqueBms.begin(), uniqueBms.end());
  uniqueBms.erase(std::unique(uniqueBms.begin(), uniqueBms.end()), uniqueBms.end());
  int nextCount = static_cast<int>(uniqueBms.size());
  tocIndex_ = std::max(0, std::min(tocIndex_, std::max(0, nextCount - 1)));
  showToast("Đã xóa đánh dấu Trang " + std::to_string(pageIdx + 1));
  filteredDirty_ = true;
  markDirtySave();
}

void App::toggleTwoPageLayout() {
  sfx_.playToggle();
  bool nextTwoPage = !settings_.twoPageSpread;
  settings_.twoPageSpread = nextTwoPage;
  if (BookItem* ab = findBookById(activeBookId_)) {
    if (ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT) {
      reflowActiveTextBook();
    } else if (nextTwoPage) {
      int total = static_cast<int>(ab->pages.size());
      if (total > 1) {
        int snapped = anchorSpreadPage(ab->currentPage, total, true);
        if (snapped != ab->currentPage) {
          ab->currentPage = snapped;
          panX_ = 0.0f;
          panY_ = 0.0f;
        }
      }
    }
  }
  showToast(nextTwoPage ? "Bố cục: 2 Trang" : "Bố cục: 1 Trang");
  readerView_.invalidateSpreadCache(true);
  markDirtySave();
}

void App::triggerL2R2Bookmark() {
  pendingTrigActive_ = false;
  if (!activeBookId_.empty() && !tocOpen_ && !quickMenuOpen_) {
    toggleBookmark();
  }
}

void App::toggleFavorite(const std::string& bookId) {
  BookItem* b = findBookById(bookId);
  if (!b) return;
  sfx_.playBookmark();
  b->favorite = !b->favorite;
  showToast(b->favorite ? "Đã thêm vào ★ Yêu thích" : "Đã gỡ khỏi ★ Yêu thích");
  gfx_.invalidateBookCover(bookId);
  filteredDirty_ = true;
  markDirtySave();
}

void App::cycleRotation() {
  sfx_.playToggle();
  panX_ = 0.0f;
  panY_ = 0.0f;
  int curIdx = 0;
  for (int i = 0; i < 4; ++i) {
    if (kRotations[i] == settings_.rotation) {
      curIdx = i;
      break;
    }
  }
  settings_.rotation = kRotations[(curIdx + 1) % 4];
  reflowActiveTextBook();
  showToast("Xoay màn hình: " + std::to_string(settings_.rotation) + "°");
  readerView_.invalidateSpreadCache();
  markDirtySave();
}

void App::cycleZoom() {
  sfx_.playToggle();
  int idx = 0;
  for (int i = 0; i < 5; ++i) {
    if (std::fabs(kZoomLevels[i] - zoomLevel_) < 0.05f) {
      idx = i;
      break;
    }
  }
  zoomLevel_ = kZoomLevels[(idx + 1) % 5];
  if (zoomLevel_ <= 1.01f) {
    zoomLevel_ = 1.0f;
    panX_ = 0.0f;
    panY_ = 0.0f;
    showToast("Phóng to: 100% (Vừa khung)");
  } else {
    float maxX = 0.0f, maxY = 0.0f;
    getPanBounds(zoomLevel_, settings_.rotation, showReaderHud_, maxX, maxY);
    panX_ = std::clamp(panX_, -maxX, maxX);
    panY_ = std::clamp(panY_, -maxY, maxY);
    showToast("Phóng to: " + std::to_string(static_cast<int>(std::llround(zoomLevel_ * 100.0f))) +
              "% · Dùng D-Pad soi góc");
  }
}

void App::startRescan() {
  if (isRescanning_.load()) return;
  if (rescanThread_.joinable()) rescanThread_.join();

  if (saveDirty_) {
    markDirtySave(true);
  }

  sfx_.playFolderSwitch();
  isRescanning_ = true;
  rescanFinished_ = false;
  rescanStatus_ = "Đang quét Books/... và tạo cache cục bộ...";

  rescanThread_ = std::thread([this]() {
    std::vector<BookItem> rescannedBooks;
    std::vector<FolderTab> newFolders;
    int folderCount = 0;
    store_.rescan(rescannedBooks, newFolders, folderCount);
    {
      std::lock_guard<std::mutex> lock(rescanMtx_);
      rescanOutBooks_ = std::move(rescannedBooks);
      rescanOutFolders_ = std::move(newFolders);
      rescanOutFolderCount_ = folderCount;
    }
    rescanFinished_ = true;
    if (wakeCallback_) wakeCallback_();
  });
}

void App::selectSearchResult(const BookItem* book) {
  if (!book) return;
  int idxInFolder = -1;
  for (int i = 0; i < static_cast<int>(filteredBooks_.size()); ++i) {
    if (filteredBooks_[i].id == book->id) {
      idxInFolder = i;
      break;
    }
  }
  if (idxInFolder >= 0) {
    selectedIndex_ = idxInFolder;
  } else {
    activeFolder_ = "all";
    rebuildFilteredBooks();
    for (int i = 0; i < static_cast<int>(filteredBooks_.size()); ++i) {
      if (filteredBooks_[i].id == book->id) {
        selectedIndex_ = i;
        break;
      }
    }
  }

  if (BookItem* target = findBookById(book->id)) {
    openBook(*target);
  }
}

void App::handleSearchKeyPress(const std::string& keyLabel) {
  sfx_.playToggle();
  if (keyLabel == "⌫") {
    if (!searchQuery_.empty()) searchQuery_.pop_back();
    searchResultIdx_ = 0;
    rebuildSearchResults();
  } else if (keyLabel == "CLEAR") {
    searchQuery_.clear();
    searchResultIdx_ = 0;
    rebuildSearchResults();
  } else if (keyLabel == "SPACE") {
    if (!searchQuery_.empty() && searchQuery_.back() != ' ' && searchQuery_.size() < 24) {
      searchQuery_.push_back(' ');
    }
    searchResultIdx_ = 0;
    rebuildSearchResults();
  } else if (keyLabel == "OK") {
    if (!searchResults_.empty()) {
      int safeIdx = std::clamp(searchResultIdx_, 0, static_cast<int>(searchResults_.size()) - 1);
      selectSearchResult(searchResults_[safeIdx]);
    } else {
      showToast("Không có sách khớp từ khóa");
    }
  } else {
    if (searchQuery_.size() < 24) {
      searchQuery_ += keyLabel;
    }
    searchResultIdx_ = 0;
    rebuildSearchResults();
  }
}

void App::onButtonDown(HandheldButton btn) {
  markNeedsRender(0.30f);
  if (btn == HandheldButton::L2) {
    heldL2_ = true;
    if (heldR2_) {
      triggerL2R2Bookmark();
      return;
    }
  } else if (btn == HandheldButton::R2) {
    heldR2_ = true;
    if (heldL2_) {
      triggerL2R2Bookmark();
      return;
    }
  }
  handleButton(btn);
}

void App::onButtonUp(HandheldButton btn) {
  if (btn == HandheldButton::L2) heldL2_ = false;
  else if (btn == HandheldButton::R2) heldR2_ = false;
}

void App::onTextChar(char ch) {
  if (!searchOpen_) return;
  markNeedsRender(0.25f);
  if (ch == '\b' || ch == 127) {
    handleSearchKeyPress("⌫");
    return;
  }
  if (ch == ' ') {
    handleSearchKeyPress("SPACE");
    return;
  }
  if (std::isalnum(static_cast<unsigned char>(ch))) {
    std::string up(1, static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    handleSearchKeyPress(up);
  }
}

void App::handleButton(HandheldButton rawBtn) {
  if (lastPressedBtn_ == rawBtn && sinceLastPressSec_ < 0.110f) {
    return;
  }
  lastPressedBtn_ = rawBtn;
  sinceLastPressSec_ = 0.0f;
  pressArmed_ = true;

  // 1. READER MODE INPUTS
  if (BookItem* ab = findBookById(activeBookId_)) {
    // 1a. TOC Modal open
    if (tocOpen_) {
      HandheldButton menuBtn = remapMenuDirection(rawBtn, settings_.rotation);
      auto chaps = BookStore::getBookChapters(*ab);
      auto bms = ab->bookmarks;
      std::sort(bms.begin(), bms.end());
      bms.erase(std::unique(bms.begin(), bms.end()), bms.end());
      int listLen = (tocTab_ == TocTab::Chapters) ? static_cast<int>(chaps.size())
                                                  : static_cast<int>(bms.size());

      if (menuBtn == HandheldButton::B || menuBtn == HandheldButton::Y) {
        sfx_.playToggle();
        tocOpen_ = false;
      } else if (menuBtn == HandheldButton::LEFT || menuBtn == HandheldButton::RIGHT ||
                 rawBtn == HandheldButton::L1 || rawBtn == HandheldButton::R1) {
        sfx_.playFolderSwitch();
        tocTab_ = (tocTab_ == TocTab::Chapters) ? TocTab::Bookmarks : TocTab::Chapters;
        if (tocTab_ == TocTab::Chapters) {
          int cIdx = 0, cTot = 0;
          std::string cTitle;
          BookStore::getCurrentChapterInfo(*ab, cIdx, cTot, cTitle, settings_.twoPageSpread);
          tocIndex_ = cIdx;
        } else {
          tocIndex_ = 0;
        }
      } else if (menuBtn == HandheldButton::UP) {
        if (listLen > 0) {
          sfx_.playHover();
          tocIndex_ = std::max(0, tocIndex_ - 1);
        }
      } else if (menuBtn == HandheldButton::DOWN) {
        if (listLen > 0) {
          sfx_.playHover();
          tocIndex_ = std::min(listLen - 1, tocIndex_ + 1);
        }
      } else if (menuBtn == HandheldButton::A) {
        if (tocTab_ == TocTab::Chapters && !chaps.empty()) {
          int ci = std::clamp(tocIndex_, 0, static_cast<int>(chaps.size()) - 1);
          jumpToPage(chaps[ci].pageIdx);
          tocOpen_ = false;
        } else if (tocTab_ == TocTab::Bookmarks && !bms.empty()) {
          int bi = std::clamp(tocIndex_, 0, static_cast<int>(bms.size()) - 1);
          jumpToPage(bms[bi]);
          tocOpen_ = false;
        }
      } else if (menuBtn == HandheldButton::X) {
        if (tocTab_ == TocTab::Bookmarks && !bms.empty()) {
          int bi = std::clamp(tocIndex_, 0, static_cast<int>(bms.size()) - 1);
          removeBookmarkPage(bms[bi]);
          tocIndex_ = std::max(0, std::min(bi, static_cast<int>(bms.size()) - 2));
        }
      }
      return;
    }

    // 1b. Quick Settings Drawer open
    if (quickMenuOpen_) {
      HandheldButton menuBtn = remapMenuDirection(rawBtn, settings_.rotation);
      constexpr int kQuickMenuCount = 9;
      constexpr int kQuickCropRow = 7;
      bool canCrop = (ab->format == BookFormat::PDF || ab->format == BookFormat::CBZ);
      auto stepQuickIdx = [&](int cur, int dir) -> int {
        int next = (cur + dir + kQuickMenuCount) % kQuickMenuCount;
        if (!canCrop && next == kQuickCropRow) {
          next = (next + dir + kQuickMenuCount) % kQuickMenuCount;
        }
        return next;
      };
      if (menuBtn == HandheldButton::B || menuBtn == HandheldButton::START) {
        sfx_.playToggle();
        quickMenuOpen_ = false;
      } else if (menuBtn == HandheldButton::UP) {
        sfx_.playHover();
        quickMenuIndex_ = stepQuickIdx(quickMenuIndex_, -1);
      } else if (menuBtn == HandheldButton::DOWN) {
        sfx_.playHover();
        quickMenuIndex_ = stepQuickIdx(quickMenuIndex_, 1);
      } else if (menuBtn == HandheldButton::LEFT || menuBtn == HandheldButton::RIGHT ||
                 menuBtn == HandheldButton::A) {
        int delta = (menuBtn == HandheldButton::LEFT) ? -1 : 1;
        if (quickMenuIndex_ == 0) {
          sfx_.playToggle();
          int cur = static_cast<int>(settings_.readerTheme);
          int next = (cur + delta + 5) % 5;
          settings_.readerTheme = kReaderThemes[next];
          readerView_.invalidateSpreadCache();
          markDirtySave();
        } else if (quickMenuIndex_ == 1) {
          sfx_.playToggle();
          int cur = static_cast<int>(settings_.pageTurnMode);
          int next = (cur + delta + 4) % 4;
          settings_.pageTurnMode = kPageTurnModes[next];
          markDirtySave();
        } else if (quickMenuIndex_ == 2) {
          sfx_.playToggle();
          int nextSize = std::clamp(settings_.fontSize + delta, 13, 24);
          if (nextSize != settings_.fontSize) {
            settings_.fontSize = nextSize;
            reflowActiveTextBook();
            readerView_.invalidateSpreadCache();
            markDirtySave();
          }
        } else if (quickMenuIndex_ == 3) {
          sfx_.playToggle();
          settings_.brightness = std::clamp(settings_.brightness + delta * 5, 20, 100);
          markDirtySave();
        } else if (quickMenuIndex_ == 4) {
          sfx_.playToggle();
          settings_.warmth = std::clamp(settings_.warmth + delta * 5, 0, 65);
          markDirtySave();
        } else if (quickMenuIndex_ == 5) {
          if (menuBtn == HandheldButton::LEFT) {
            toggleTwoPageLayout();
          } else {
            cycleRotation();
          }
        } else if (quickMenuIndex_ == 6) {
          sfx_.playToggle();
          settings_.imageBgEdgeMatch = !settings_.imageBgEdgeMatch;
          readerView_.invalidateSpreadCache();
          showToast(settings_.imageBgEdgeMatch ? "Nền PDF/CBZ: Theo mép trang"
                                               : "Nền PDF/CBZ: Theo màu nền");
          markDirtySave();
        } else if (quickMenuIndex_ == 7) {
          if (canCrop) {
            sfx_.playToggle();
            settings_.smartAutoCrop = !settings_.smartAutoCrop;
            readerView_.invalidateSpreadCache();
            showToast(settings_.smartAutoCrop ? "Cắt viền thông minh: Bật"
                                              : "Cắt viền thông minh: Tắt");
            markDirtySave();
          }
        } else if (quickMenuIndex_ == 8) {
          sfx_.playToggle();
          settings_.showReaderStats = !settings_.showReaderStats;
          if (settings_.showReaderStats) {
            BookStore::readSystemStats(sysStats_);
            statsPollTimer_ = 0.0f;
          }
          markDirtySave();
        }
      }
      return;
    }

    // 1c. Reading Page Navigation
    HandheldButton btn = remapReaderDirection(rawBtn, settings_.rotation);
    if (btn == HandheldButton::SELECT) {
      sfx_.playToggle();
      showReaderHud_ = !showReaderHud_;
      reflowActiveTextBook();
      if (zoomLevel_ > 1.01f) {
        float maxX = 0.0f, maxY = 0.0f;
        getPanBounds(zoomLevel_, settings_.rotation, showReaderHud_, maxX, maxY);
        panX_ = std::clamp(panX_, -maxX, maxX);
        panY_ = std::clamp(panY_, -maxY, maxY);
      }
      readerView_.invalidateSpreadCache();
      markDirtySave();
    } else if (btn == HandheldButton::A) {
      cycleRotation();
    } else if (zoomLevel_ > 1.01f &&
               (rawBtn == HandheldButton::LEFT || rawBtn == HandheldButton::RIGHT ||
                rawBtn == HandheldButton::UP || rawBtn == HandheldButton::DOWN)) {
      HandheldButton panBtn = remapMenuDirection(rawBtn, settings_.rotation);
      float step = std::round(70.0f * std::min(2.0f, zoomLevel_));
      float maxX = 0.0f, maxY = 0.0f;
      getPanBounds(zoomLevel_, settings_.rotation, showReaderHud_, maxX, maxY);
      if (panBtn == HandheldButton::RIGHT) panX_ -= step;
      else if (panBtn == HandheldButton::LEFT) panX_ += step;
      else if (panBtn == HandheldButton::DOWN) panY_ -= step;
      else if (panBtn == HandheldButton::UP) panY_ += step;
      panX_ = std::clamp(panX_, -maxX, maxX);
      panY_ = std::clamp(panY_, -maxY, maxY);
    } else if (btn == HandheldButton::RIGHT) {
      turnPage(true);
    } else if (btn == HandheldButton::LEFT) {
      turnPage(false);
    } else if (btn == HandheldButton::DOWN) {
      scrubByPercent(true);
    } else if (btn == HandheldButton::UP) {
      scrubByPercent(false);
    } else if (btn == HandheldButton::R1) {
      jumpChapter(true);
    } else if (btn == HandheldButton::L1) {
      jumpChapter(false);
    } else if (btn == HandheldButton::R2 || btn == HandheldButton::L2) {
      HandheldButton otherBtn = (btn == HandheldButton::R2) ? HandheldButton::L2 : HandheldButton::R2;
      if ((otherBtn == HandheldButton::L2 && heldL2_) ||
          (otherBtn == HandheldButton::R2 && heldR2_)) {
        triggerL2R2Bookmark();
        return;
      }
      if (pendingTrigActive_ && pendingTrigBtn_ == otherBtn && pendingTrigElapsed_ <= 0.15f) {
        triggerL2R2Bookmark();
        return;
      }
      pendingTrigActive_ = true;
      pendingTrigBtn_ = btn;
      pendingTrigElapsed_ = 0.0f;
      trigArmed_ = true;
    } else if (btn == HandheldButton::R3) {
      cycleZoom();
    } else if (btn == HandheldButton::X) {
      toggleTwoPageLayout();
    } else if (btn == HandheldButton::Y) {
      sfx_.playToggle();
      tocTab_ = TocTab::Chapters;
      int cIdx = 0, cTot = 0;
      std::string cTitle;
      BookStore::getCurrentChapterInfo(*ab, cIdx, cTot, cTitle, settings_.twoPageSpread);
      tocIndex_ = cIdx;
      tocOpen_ = true;
    } else if (btn == HandheldButton::START) {
      sfx_.playToggle();
      bool canCrop = (ab->format == BookFormat::PDF || ab->format == BookFormat::CBZ);
      if (!canCrop && quickMenuIndex_ == 7) {
        quickMenuIndex_ = 8;
      }
      quickMenuOpen_ = true;
    } else if (btn == HandheldButton::B) {
      if (showReaderHud_) {
        sfx_.playToggle();
        showReaderHud_ = false;
        reflowActiveTextBook();
        readerView_.invalidateSpreadCache();
        markDirtySave();
      } else if (zoomLevel_ > 1.01f) {
        sfx_.playToggle();
        zoomLevel_ = 1.0f;
        panX_ = 0.0f;
        panY_ = 0.0f;
        showToast("Đã thu về 100% · Bấm [B] lần nữa để về Thư viện");
      } else {
        closeBook();
      }
    }
    return;
  }

  // 2. EXIT CONFIRMATION MODAL INPUTS
  if (exitConfirmOpen_) {
    if (rawBtn == HandheldButton::B || rawBtn == HandheldButton::SELECT) {
      sfx_.playToggle();
      exitConfirmOpen_ = false;
    } else if (rawBtn == HandheldButton::A) {
      sfx_.playCloseBook();
      exitConfirmOpen_ = false;
      markDirtySave(true);
      shouldQuit_ = true;
    }
    return;
  }

  // 3. SEARCH VIRTUAL KEYBOARD MODAL INPUTS
  if (searchOpen_) {
    if (rawBtn == HandheldButton::B) {
      sfx_.playToggle();
      searchOpen_ = false;
    } else if (rawBtn == HandheldButton::UP) {
      sfx_.playHover();
      searchKeyRow_ = (searchKeyRow_ + 3) % 4;
    } else if (rawBtn == HandheldButton::DOWN) {
      sfx_.playHover();
      searchKeyRow_ = (searchKeyRow_ + 1) % 4;
    } else if (rawBtn == HandheldButton::LEFT) {
      sfx_.playHover();
      searchKeyCol_ = (searchKeyCol_ + 9) % 10;
    } else if (rawBtn == HandheldButton::RIGHT) {
      sfx_.playHover();
      searchKeyCol_ = (searchKeyCol_ + 1) % 10;
    } else if (rawBtn == HandheldButton::L1) {
      if (!searchResults_.empty()) {
        sfx_.playHover();
        int sz = static_cast<int>(searchResults_.size());
        searchResultIdx_ = (searchResultIdx_ - 1 + sz) % sz;
      }
    } else if (rawBtn == HandheldButton::R1) {
      if (!searchResults_.empty()) {
        sfx_.playHover();
        int sz = static_cast<int>(searchResults_.size());
        searchResultIdx_ = (searchResultIdx_ + 1) % sz;
      }
    } else if (rawBtn == HandheldButton::A) {
      const char* lbl = KEYBOARD_ROWS[searchKeyRow_][searchKeyCol_];
      if (lbl) handleSearchKeyPress(lbl);
    } else if (rawBtn == HandheldButton::X) {
      handleSearchKeyPress("⌫");
    } else if (rawBtn == HandheldButton::Y) {
      handleSearchKeyPress("CLEAR");
    } else if (rawBtn == HandheldButton::START) {
      if (!searchResults_.empty()) {
        int safeIdx = std::clamp(searchResultIdx_, 0, static_cast<int>(searchResults_.size()) - 1);
        selectSearchResult(searchResults_[safeIdx]);
      } else {
        showToast("Không có sách khớp từ khóa");
      }
    }
    return;
  }

  // 4. BOOK INFO MODAL INPUTS
  if (BookItem* ib = findBookById(infoBookId_)) {
    if (rawBtn == HandheldButton::B || rawBtn == HandheldButton::X) {
      sfx_.playToggle();
      infoBookId_.clear();
    } else if (rawBtn == HandheldButton::A) {
      openBook(*ib);
    } else if (rawBtn == HandheldButton::R1 && ib->currentPage > 0) {
      restartBookFromBeginning(*ib);
    } else if (rawBtn == HandheldButton::Y) {
      toggleFavorite(ib->id);
    } else if (rawBtn == HandheldButton::UP || rawBtn == HandheldButton::DOWN) {
      sfx_.playHover();
      float delta = (rawBtn == HandheldButton::UP) ? -100.0f : 100.0f;
      infoTargetScrollY_ = std::clamp(infoTargetScrollY_ + delta, 0.0f, std::max(0.0f, infoMaxScrollY_));
    }
    return;
  }

  // 5. GLOBAL SETTINGS MODAL INPUTS
  if (settingsOpen_) {
    if (rawBtn == HandheldButton::B || rawBtn == HandheldButton::START) {
      sfx_.playToggle();
      settingsOpen_ = false;
    } else if (rawBtn == HandheldButton::L1 || rawBtn == HandheldButton::R1) {
      sfx_.playFolderSwitch();
      int cur = static_cast<int>(settingsTab_);
      int dir = (rawBtn == HandheldButton::R1) ? 1 : -1;
      int next = (cur + dir + 3) % 3;
      settingsTab_ = static_cast<SettingsTab>(next);
      copyTargetScrollY_ = 0.0f;
    } else if (settingsTab_ == SettingsTab::General) {
      if (rawBtn == HandheldButton::UP) {
        sfx_.playHover();
        settingsRow_ = (settingsRow_ + 8) % 9;
      } else if (rawBtn == HandheldButton::DOWN) {
        sfx_.playHover();
        settingsRow_ = (settingsRow_ + 1) % 9;
      } else if (rawBtn == HandheldButton::LEFT || rawBtn == HandheldButton::RIGHT ||
                 rawBtn == HandheldButton::A) {
        int delta = (rawBtn == HandheldButton::LEFT) ? -1 : 1;
        if (settingsRow_ == 0) {
          sfx_.playToggle();
          settings_.sfxEnabled = !settings_.sfxEnabled;
          sfx_.configure(settings_.sfxEnabled, settings_.sfxVolume);
          markDirtySave();
        } else if (settingsRow_ == 1) {
          settings_.sfxVolume = std::clamp(std::round((settings_.sfxVolume + delta * 0.1f) * 10.0f) / 10.0f, 0.0f, 1.0f);
          sfx_.configure(settings_.sfxEnabled, settings_.sfxVolume);
          sfx_.playToggle();
          markDirtySave();
        } else if (settingsRow_ == 2) {
          int cur = static_cast<int>(viewMode_);
          int next = (cur + delta + 8) % 8;
          selectViewMode(getViewModes()[next].mode);
        } else if (settingsRow_ == 3) {
          sfx_.playToggle();
          int cur = static_cast<int>(settings_.sortBy);
          int next = (cur + delta + 9) % 9;
          settings_.sortBy = getSortModes()[next].mode;
          selectedIndex_ = 0;
          pendingFocusBookId_.clear();
          filteredDirty_ = true;
          rebuildFilteredBooks(false);
          showToast(std::string("Sắp xếp: ") + getSortModes()[next].label);
          markDirtySave();
        } else if (settingsRow_ == 4) {
          sfx_.playToggle();
          settings_.libraryCoverAmbient = !settings_.libraryCoverAmbient;
          showToast(settings_.libraryCoverAmbient ? "Màu nền Thư viện: Theo bìa sách"
                                                  : "Màu nền Thư viện: Mặc định");
          markDirtySave();
        } else if (settingsRow_ == 5) {
          sfx_.playToggle();
          settings_.uiBrightness = std::clamp(settings_.uiBrightness + delta * 5, 60, 160);
          markDirtySave();
        } else if (settingsRow_ == 6) {
          sfx_.playToggle();
          settings_.uiTone = std::clamp(settings_.uiTone + delta * 5, -50, 50);
          markDirtySave();
        } else if (settingsRow_ == 7) {
          sfx_.playToggle();
          settings_.showHints = !settings_.showHints;
          markDirtySave();
        } else if (settingsRow_ == 8 && rawBtn == HandheldButton::A) {
          startRescan();
        }
      }
    } else if (settingsTab_ == SettingsTab::Controls) {
      if (rawBtn == HandheldButton::LEFT || rawBtn == HandheldButton::RIGHT ||
          rawBtn == HandheldButton::A) {
        sfx_.playToggle();
        guideSubTab_ = (guideSubTab_ == GuideSubTab::Keys) ? GuideSubTab::Copy : GuideSubTab::Keys;
        copyTargetScrollY_ = 0.0f;
      } else if (guideSubTab_ == GuideSubTab::Copy &&
                 (rawBtn == HandheldButton::UP || rawBtn == HandheldButton::DOWN)) {
        sfx_.playHover();
        float delta = (rawBtn == HandheldButton::UP) ? -100.0f : 100.0f;
        copyTargetScrollY_ = std::clamp(copyTargetScrollY_ + delta, 0.0f, std::max(0.0f, copyMaxScrollY_));
      }
    }
    return;
  }

  // 6. LIBRARY STAGE INPUTS
  if (rawBtn == HandheldButton::SELECT) {
    sfx_.playToggle();
    exitConfirmOpen_ = true;
  } else if (rawBtn == HandheldButton::B) {
    sfx_.playToggle();
    searchQuery_.clear();
    searchResultIdx_ = 0;
    searchKeyRow_ = 1;
    searchKeyCol_ = 0;
    rebuildSearchResults();
    searchOpen_ = true;
  } else if (rawBtn == HandheldButton::L1 || rawBtn == HandheldButton::R1) {
    if (folderTabs_.empty()) return;
    int cur = 0;
    for (int i = 0; i < static_cast<int>(folderTabs_.size()); ++i) {
      if (folderTabs_[i].id == activeFolder_) {
        cur = i;
        break;
      }
    }
    int dir = (rawBtn == HandheldButton::R1) ? 1 : -1;
    int totalF = static_cast<int>(folderTabs_.size());
    int next = (cur + dir + totalF) % totalF;
    selectFolder(folderTabs_[next].id);
  } else if (rawBtn == HandheldButton::L2 || rawBtn == HandheldButton::R2) {
    if (filteredBooks_.empty()) return;
    int total = static_cast<int>(filteredBooks_.size());
    int safeIdx = std::clamp(selectedIndex_, 0, total - 1);
    int target = 0;
    if (rawBtn == HandheldButton::R2) {
      target = (safeIdx == total - 1) ? 0 : std::min(total - 1, safeIdx + 10);
    } else {
      target = (safeIdx == 0) ? (total - 1) : std::max(0, safeIdx - 10);
    }
    sfx_.playFolderSwitch();
    selectedIndex_ = target;
    requestVisibleBookThumbs();
    showToast(std::string(rawBtn == HandheldButton::R2 ? "+10 cuốn" : "-10 cuốn") +
              " · Vị trí " + std::to_string(target + 1) + "/" + std::to_string(total));
    markDirtySave();
  } else if (rawBtn == HandheldButton::Y) {
    int cur = static_cast<int>(viewMode_);
    int next = (cur + 1) % 8;
    selectViewMode(getViewModes()[next].mode);
  } else if (rawBtn == HandheldButton::START) {
    sfx_.playToggle();
    settingsOpen_ = true;
    copyTargetScrollY_ = 0.0f;
  } else if (rawBtn == HandheldButton::X) {
    if (!filteredBooks_.empty()) {
      int safeIdx = std::clamp(selectedIndex_, 0, static_cast<int>(filteredBooks_.size()) - 1);
      sfx_.playToggle();
      infoBookId_ = filteredBooks_[safeIdx].id;
      infoTargetScrollY_ = 0.0f;
      infoMaxScrollY_ = 0.0f;
    }
  } else if (rawBtn == HandheldButton::A) {
    if (!filteredBooks_.empty()) {
      int safeIdx = std::clamp(selectedIndex_, 0, static_cast<int>(filteredBooks_.size()) - 1);
      if (BookItem* target = findBookById(filteredBooks_[safeIdx].id)) {
        openBook(*target);
      }
    }
  } else if (rawBtn == HandheldButton::LEFT || rawBtn == HandheldButton::RIGHT ||
             rawBtn == HandheldButton::UP || rawBtn == HandheldButton::DOWN) {
    if (filteredBooks_.empty()) return;

    if (viewMode_ == LibraryViewMode::Sphere &&
        (rawBtn == HandheldButton::UP || rawBtn == HandheldButton::DOWN)) {
      sfx_.playHover();
      sphereTilt_ += (rawBtn == HandheldButton::UP) ? -1.0f : 1.0f;
      markDirtySave();
      return;
    }

    bool isRowGrid = (viewMode_ == LibraryViewMode::Grid || viewMode_ == LibraryViewMode::Bookshelf);
    int step = 0;
    if (rawBtn == HandheldButton::LEFT) step = -1;
    else if (rawBtn == HandheldButton::RIGHT) step = 1;
    else if (isRowGrid) step = (rawBtn == HandheldButton::UP) ? -5 : 5;
    else step = (rawBtn == HandheldButton::UP) ? -1 : 1;

    int total = static_cast<int>(filteredBooks_.size());
    int safeIdx = std::clamp(selectedIndex_, 0, total - 1);
    int nextIdx = ((safeIdx + step) % total + total) % total;
    if (nextIdx != safeIdx) {
      sfx_.playHover();
      selectedIndex_ = nextIdx;
      requestVisibleBookThumbs();
      markDirtySave();
    }
  }
}

void App::update(float realDt) {
  bool wasAnimating = needsContinuousRender();
  float wallDt = std::clamp(realDt, 0.0f, 2.0f);
  float dt = std::clamp(realDt, 0.001f, 0.05f);
  timeSec_ += wallDt;
  if (pressArmed_) {
    pressArmed_ = false;
  } else {
    sinceLastPressSec_ += wallDt;
  }
  if (burstArmed_) {
    burstArmed_ = false;
  } else if (interactionBurstSec_ > 0.0f) {
    interactionBurstSec_ = std::max(0.0f, interactionBurstSec_ - wallDt);
  }

  // Poll async worker decoded images & PDF metadata
  std::vector<DecodedImage> imgs;
  std::vector<BookStore::PdfMetaUpdate> pdfs;
  store_.pollWorkerResults(imgs, pdfs);
  if (!imgs.empty() || !pdfs.empty()) {
    markNeedsRender(0.25f);
  }
  bool readerNeedsRefresh = false;

  for (const auto& img : imgs) {
    gfx_.uploadDecodedImage(img);
    if (img.key.rfind("thumb:", 0) == 0) {
      std::string bid = img.key.substr(6);
      if (img.ok && img.hasDominantColor) {
        if (BookItem* b = findBookById(bid)) {
          b->thumbAmbientColor = img.dominantColor;
          b->hasThumbAmbient = true;
        }
        for (auto& fb : filteredBooks_) {
          if (fb.id == bid) {
            fb.thumbAmbientColor = img.dominantColor;
            fb.hasThumbAmbient = true;
            break;
          }
        }
      }
      gfx_.invalidateBookCover(bid);
    } else if (!activeBookId_.empty() &&
               (img.key.rfind("cbz:" + activeBookId_ + ":", 0) == 0 ||
                img.key.rfind("pdf:" + activeBookId_ + ":", 0) == 0 ||
                img.key.rfind("epub:" + activeBookId_ + ":", 0) == 0)) {
      readerNeedsRefresh = true;
    }
  }

  for (const auto& u : pdfs) {
    if (BookItem* b = findBookById(u.bookId)) {
      b->totalPages = std::max(1, u.totalPages);
      b->currentPage = std::min(b->currentPage, b->totalPages - 1);
      b->bookmarks.erase(std::remove_if(b->bookmarks.begin(), b->bookmarks.end(),
                                        [&](int p) { return p < 0 || p >= b->totalPages; }),
                         b->bookmarks.end());
      b->needsPdfMeta = false;
      if (!u.title.empty()) b->title = u.title;
      if (!u.author.empty()) b->author = u.author;
      if (!u.coverImagePath.empty()) {
        b->coverImagePath = u.coverImagePath;
        if (u.hasThumbAmbient) {
          b->thumbAmbientColor = u.thumbAmbientColor;
          b->hasThumbAmbient = true;
        }
        store_.requestImageDecode("thumb:" + b->id, 420);
      }
      b->pdfMeta = u.pdfMeta;
      if (!u.pdfChapters.empty()) {
        b->pdfChapters = u.pdfChapters;
        b->chapterCount = static_cast<int>(u.pdfChapters.size());
      }
      gfx_.invalidateBookCover(u.bookId);
      filteredDirty_ = true;
      if (b->id == activeBookId_) {
        if (b->pagesLoaded && static_cast<int>(b->pages.size()) < b->totalPages) {
          b->pages.clear();
          for (int i = 0; i < b->totalPages; ++i) {
            BookPage pg;
            pg.chapter = "Trang " + std::to_string(i + 1);
            pg.imageKey = "pdf:" + b->id + ":" + std::to_string(i);
            pg.isImagePage = true;
            b->pages.push_back(std::move(pg));
          }
        }
        prefetchReaderPages(*b);
        readerNeedsRefresh = true;
      }
    }
  }
  if (readerNeedsRefresh) {
    readerView_.invalidateSpreadCache();
  }

  // Handle background rescan completion
  if (rescanFinished_.exchange(false)) {
    if (rescanThread_.joinable()) rescanThread_.join();
    int folderCount = 0;
    {
      std::lock_guard<std::mutex> lock(rescanMtx_);
      books_ = std::move(rescanOutBooks_);
      folderTabs_ = std::move(rescanOutFolders_);
      folderCount = rescanOutFolderCount_;
    }

    bool folderExists = false;
    for (const auto& f : folderTabs_) {
      if (f.id == activeFolder_) {
        folderExists = true;
        break;
      }
    }
    if (!folderExists) activeFolder_ = "all";

    filteredDirty_ = true;
    rebuildFilteredBooks(true);
    for (const auto& b : books_) gfx_.invalidateBookCover(b.id);
    preloadAssets();

    rescanStatus_ = "Đã cập nhật cache: " + std::to_string(folderCount) +
                    " thư mục · " + std::to_string(books_.size()) + " đầu sách";
    isRescanning_ = false;
    sfx_.playToggle();
    showToast("Đã quét lại thư mục Books");
    markNeedsRender(0.35f);
    markDirtySave(true);
  }

  // Pending single L2/R2 delayed trigger vs simultaneous L2+R2 bookmark chord
  if (pendingTrigActive_) {
    if (trigArmed_) {
      trigArmed_ = false;
    } else {
      pendingTrigElapsed_ += wallDt;
      if (pendingTrigElapsed_ >= 0.115f) {
        pendingTrigActive_ = false;
        HandheldButton fired = pendingTrigBtn_;
        if (!activeBookId_.empty()) {
          int delta = (fired == HandheldButton::R2) ? 5 : -5;
          settings_.brightness = std::clamp(settings_.brightness + delta, 20, 100);
          sfx_.playToggle();
          showToast("Độ sáng: " + std::to_string(settings_.brightness) + "%");
          markNeedsRender(0.20f);
          markDirtySave();
        }
      }
    }
  }

  if (toastTimer_ > 0.0f) {
    if (toastArmed_) {
      toastArmed_ = false;
    } else {
      toastTimer_ -= wallDt;
      if (toastTimer_ <= 0.0f) {
        toastTimer_ = 0.0f;
        toastText_.clear();
        frameDirty_ = true;
      }
    }
  }

  if (bookOpenAnimActive_) {
    bookOpenAnimElapsed_ += dt;
    if (bookOpenAnimElapsed_ >= 0.48f) {
      bookOpenAnimActive_ = false;
      frameDirty_ = true;
    }
  }

  if (!activeBookId_.empty() && !bookOpenAnimActive_) {
    readingAccumSec_ += wallDt;
    if (readingAccumSec_ >= 15.0f) {
      int64_t add = static_cast<int64_t>(readingAccumSec_);
      readingAccumSec_ -= static_cast<float>(add);
      if (BookItem* ab = findBookById(activeBookId_)) {
        ab->readingSeconds += add;
        markDirtySave();
      }
    }
  }

  if (saveDirty_) {
    saveDebounceSec_ -= wallDt;
    if (saveDebounceSec_ <= 0.0f) {
      saveDirty_ = false;
      store_.saveState(buildStateBundle(), books_);
    }
  }

  statusPollTimer_ += wallDt;
  if (statusPollTimer_ >= 10.0f) {
    statusPollTimer_ = 0.0f;
    std::string prevClk = clockText_;
    BatteryInfo prevBat = battery_;
    refreshClockAndBattery();
    if (prevClk != clockText_ || prevBat.level != battery_.level || prevBat.charging != battery_.charging) {
      frameDirty_ = true;
    }
  }

  bool telemetryVisible = isInReader() ? settings_.showReaderStats : settings_.showHints;
  if (telemetryVisible) {
    statsPollTimer_ += wallDt;
    if (statsPollTimer_ >= 1.0f) {
      statsPollTimer_ = 0.0f;
      BookStore::readSystemStats(sysStats_);
      frameDirty_ = true;
    }
  }

  if (filteredDirty_) {
    rebuildFilteredBooks(true);
  }

  if (BookItem* ab = findBookById(activeBookId_)) {
    if ((ab->format == BookFormat::EPUB || ab->format == BookFormat::TXT) &&
        !ab->textChapters.empty() &&
        ab->textLayoutSig != Gfx::makeTextLayoutSig(settings_, showReaderHud_)) {
      reflowActiveTextBook();
    }
    ReaderRenderContext rctx{
      *ab,
      settings_,
      showReaderHud_,
      quickMenuOpen_,
      quickMenuIndex_,
      tocOpen_,
      tocTab_,
      tocIndex_,
      zoomLevel_,
      panX_,
      panY_,
      turnAnimKey_,
      turnNext_,
      turnFromPage_,
      clockText_,
      battery_,
      toastText_,
      sysStats_,
      timeSec_
    };
    readerView_.update(dt, gfx_, rctx);
  } else {
    LibraryRenderContext lctx{
      filteredBooks_,
      folderTabs_,
      activeFolder_,
      viewMode_,
      selectedIndex_,
      sphereTilt_,
      settings_,
      clockText_,
      battery_,
      toastText_,
      sysStats_,
      timeSec_
    };
    libraryView_.update(dt, lctx);
  }

  modals_.update(dt,
                 searchOpen_,
                 !infoBookId_.empty(),
                 settingsOpen_,
                 exitConfirmOpen_,
                 bookOpenAnimElapsed_);

  if (wasAnimating && !needsContinuousRender()) {
    frameDirty_ = true;
  }
}

void App::render() {
  frameDirty_ = false;
  gfx_.setUiDisplayAdjust(settings_.uiBrightness, settings_.uiTone);
  glViewport(0, 0, gfx_.fbWidth(), gfx_.fbHeight());
  NVGcolor bgClr = gfx_.ui(4, 6, 11, 255);
  glClearColor(bgClr.r, bgClr.g, bgClr.b, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

  if (const BookItem* ab = findBookById(activeBookId_)) {
    ReaderRenderContext rctx{
      *ab,
      settings_,
      showReaderHud_,
      quickMenuOpen_,
      quickMenuIndex_,
      tocOpen_,
      tocTab_,
      tocIndex_,
      zoomLevel_,
      panX_,
      panY_,
      turnAnimKey_,
      turnNext_,
      turnFromPage_,
      clockText_,
      battery_,
      toastText_,
      sysStats_,
      timeSec_
    };
    readerView_.render(gfx_, store_, rctx);
  } else {
    LibraryRenderContext lctx{
      filteredBooks_,
      folderTabs_,
      activeFolder_,
      viewMode_,
      selectedIndex_,
      sphereTilt_,
      settings_,
      clockText_,
      battery_,
      toastText_,
      sysStats_,
      timeSec_
    };
    libraryView_.render(gfx_, lctx);

    if (searchOpen_) {
      std::string folderLabel = "Tất cả";
      if (!filteredBooks_.empty()) {
        for (const auto& f : folderTabs_) {
          if (f.id == activeFolder_) {
            folderLabel = f.label;
            break;
          }
        }
      }
      modals_.renderSearchModal(gfx_,
                                searchQuery_,
                                searchResults_,
                                searchResultIdx_,
                                searchKeyRow_,
                                searchKeyCol_,
                                folderLabel,
                                timeSec_);
    } else if (const BookItem* ib = findBookById(infoBookId_)) {
      modals_.renderBookInfoModal(gfx_, *ib, infoTargetScrollY_, infoMaxScrollY_);
    } else if (settingsOpen_) {
      modals_.renderSettingsModal(gfx_,
                                  settings_,
                                  viewMode_,
                                  settingsTab_,
                                  guideSubTab_,
                                  settingsRow_,
                                  isRescanning_.load(),
                                  rescanStatus_,
                                  copyTargetScrollY_,
                                  copyMaxScrollY_,
                                  timeSec_);
    } else if (exitConfirmOpen_) {
      modals_.renderExitConfirmModal(gfx_);
    }
  }

  if (bookOpenAnimActive_) {
    modals_.renderBookOpenAnim(gfx_, bookOpenAnimBook_, bookOpenAnimElapsed_ / 0.46f);
  }
}

} // namespace cozy
