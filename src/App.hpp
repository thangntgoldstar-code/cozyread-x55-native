#pragma once

#include "AudioSfx.hpp"
#include "BookStore.hpp"
#include "Gfx.hpp"
#include "LibraryView.hpp"
#include "Modals.hpp"
#include "ReaderView.hpp"
#include "Types.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cozy {

class App {
public:
  App() = default;
  ~App();

  bool init(const std::string& portDir, const std::string& booksDir);
  void shutdown();

  void update(float dt);
  void render();

  void onButtonDown(HandheldButton btn);
  void onButtonUp(HandheldButton btn);
  void onTextChar(char ch);
  void onViewportResized(int fbW, int fbH);

  bool shouldQuit() const { return shouldQuit_; }
  bool isSearchOpen() const { return searchOpen_; }
  bool isInReader() const { return !activeBookId_.empty(); }

  void setDisplayRefreshHz(int hz);
  void setMeasuredUiFps(int fps);
  bool needsContinuousRender() const;
  bool shouldRenderFrame() const { return frameDirty_ || needsContinuousRender(); }
  int recommendedWaitMs() const;
  void markNeedsRender(float burstSec = 0.25f);
  void setWorkerWakeCallback(std::function<void()> cb);

private:
  BookItem* findBookById(const std::string& id);
  const BookItem* findBookById(const std::string& id) const;

  void rebuildFilteredBooks(bool preserveFocus = false);
  void rebuildSearchResults();
  void clampIndices();

  void requestVisibleBookThumbs();
  void prefetchReaderPages(const BookItem& book);
  void preloadAssets();

  void showToast(const std::string& msg, float durationSec = 2.4f);
  void markDirtySave(bool immediate = false);
  PersistedStateBundle buildStateBundle() const;

  void selectFolder(const std::string& folderId);
  void selectViewMode(LibraryViewMode mode);
  void openBook(BookItem& book, bool silent = false, bool preserveHud = false);
  void closeBook();
  void restartBookFromBeginning(BookItem& book);
  void reflowActiveTextBook();

  void turnPage(bool next);
  void jumpToPage(int pageIdx, const std::string& customToast = "");
  void jumpChapter(bool next);
  void scrubByPercent(bool forward);
  void toggleBookmark();
  void removeBookmarkPage(int pageIdx);
  void toggleTwoPageLayout();
  void triggerL2R2Bookmark();
  void toggleFavorite(const std::string& bookId);
  void cycleRotation();
  void cycleZoom();
  void startRescan();
  void handleSearchKeyPress(const std::string& keyLabel);
  void selectSearchResult(const BookItem* book);
  void handleButton(HandheldButton rawBtn);

  static void getPanBounds(float zoom, int rotation, bool showHud, float& outMaxX, float& outMaxY);
  static HandheldButton remapReaderDirection(HandheldButton btn, int rotation);
  static HandheldButton remapMenuDirection(HandheldButton btn, int rotation);
  void refreshClockAndBattery();

  BookStore store_;
  Gfx gfx_;
  AudioSfx sfx_;
  LibraryView libraryView_;
  ReaderView readerView_;
  ModalsRenderer modals_;

  std::vector<BookItem> books_;
  std::vector<FolderTab> folderTabs_;
  std::vector<BookItem> filteredBooks_;
  bool filteredDirty_ = true;

  std::string activeFolder_ = "all";
  LibraryViewMode viewMode_ = LibraryViewMode::CoverFlow;
  int selectedIndex_ = 0;
  std::string pendingFocusBookId_;
  float sphereTilt_ = 0.0f;

  std::string activeBookId_;
  AppSettings settings_;
  bool showReaderHud_ = false;
  bool quickMenuOpen_ = false;
  int quickMenuIndex_ = 0;
  bool tocOpen_ = false;
  TocTab tocTab_ = TocTab::Chapters;
  int tocIndex_ = 0;
  float zoomLevel_ = 1.0f;
  float panX_ = 0.0f;
  float panY_ = 0.0f;

  // Search modal
  bool searchOpen_ = false;
  std::string searchQuery_;
  int searchKeyRow_ = 1;
  int searchKeyCol_ = 0;
  int searchResultIdx_ = 0;
  std::vector<const BookItem*> searchResults_;

  // Book info modal
  std::string infoBookId_;
  float infoTargetScrollY_ = 0.0f;
  float infoMaxScrollY_ = 0.0f;

  // Settings modal
  bool settingsOpen_ = false;
  SettingsTab settingsTab_ = SettingsTab::General;
  GuideSubTab guideSubTab_ = GuideSubTab::Keys;
  int settingsRow_ = 0;
  float copyTargetScrollY_ = 0.0f;
  float copyMaxScrollY_ = 0.0f;

  // Background rescan
  std::thread rescanThread_;
  std::mutex rescanMtx_;
  std::atomic<bool> isRescanning_{false};
  std::atomic<bool> rescanFinished_{false};
  std::vector<BookItem> rescanOutBooks_;
  std::vector<FolderTab> rescanOutFolders_;
  int rescanOutFolderCount_ = 0;
  std::string rescanStatus_;

  // Exit confirm
  bool exitConfirmOpen_ = false;
  bool shouldQuit_ = false;

  // Animations & timers
  float timeSec_ = 0.0f;
  std::string toastText_;
  float toastTimer_ = 0.0f;

  int turnAnimKey_ = 0;
  bool turnNext_ = true;
  int turnFromPage_ = 0;

  bool bookOpenAnimActive_ = false;
  BookItem bookOpenAnimBook_;
  float bookOpenAnimElapsed_ = 0.0f;

  // L2+R2 simultaneous chord & debounce
  bool heldL2_ = false;
  bool heldR2_ = false;
  bool pendingTrigActive_ = false;
  HandheldButton pendingTrigBtn_ = HandheldButton::L2;
  float pendingTrigElapsed_ = 0.0f;
  bool trigArmed_ = false;
  HandheldButton lastPressedBtn_ = HandheldButton::COUNT;
  float sinceLastPressSec_ = 1.0f;
  bool pressArmed_ = false;

  // Active reading session timer & persistence debounce
  float readingAccumSec_ = 0.0f;
  bool saveDirty_ = false;
  float saveDebounceSec_ = 0.0f;

  // Clock & battery & system telemetry
  std::string clockText_ = "12:00";
  BatteryInfo battery_{88, false};
  float statusPollTimer_ = 0.0f;
  SystemStats sysStats_{};
  float statsPollTimer_ = 0.0f;
  bool frameDirty_ = true;
  float interactionBurstSec_ = 0.5f;
  bool burstArmed_ = false;
  bool toastArmed_ = false;
  std::function<void()> wakeCallback_;
};

} // namespace cozy
