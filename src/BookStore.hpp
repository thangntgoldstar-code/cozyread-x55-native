#pragma once

#include "Types.hpp"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace cozy {

struct DecodedImage {
  std::string key;
  int width = 0;
  int height = 0;
  std::vector<uint8_t> rgba;
  ColorRGBA dominantColor{56, 189, 248, 84};
  bool hasDominantColor = false;
  ColorRGBA edgeColor{0x12, 0x16, 0x20, 255};
  bool hasEdgeColor = false;
  PageEdgeProfile edgeProfile;
  PageCropBox cropBox;
  PageEdgeProfile cropEdgeProfile;
  bool ok = false;
};

struct PersistedStateBundle {
  AppSettings settings;
  std::string activeFolder = "all";
  LibraryViewMode viewMode = LibraryViewMode::CoverFlow;
  int selectedIndex = 0;
  std::string activeBookId;
  float sphereTilt = 0.0f;
  bool showReaderHud = false;
  bool hasSaved = false;
};

class BookStore {
public:
  static constexpr int READER_PDF_TARGET_W = 1040;
  static constexpr int READER_CBZ_TARGET_W = 1280;

  BookStore() = default;
  ~BookStore();

  void init(const std::string& portDir, const std::string& booksDir);
  void shutdown();
  void setWakeCallback(std::function<void()> cb);

  // Scans / loads cache.json + progress.json
  PersistedStateBundle loadInitial(std::vector<BookItem>& outBooks,
                                   std::vector<FolderTab>& outFolders,
                                   bool& outFirstScan);

  void rescan(std::vector<BookItem>& ioBooks,
              std::vector<FolderTab>& outFolders,
              int& outFolderCount);

  void saveState(const PersistedStateBundle& bundle,
                 const std::vector<BookItem>& books);

  // Lazy load EPUB/TXT/CBZ pages when opening a book
  bool loadBookPages(BookItem& book);

  // Request async image/PDF page decode (results arrive via pollReadyImages)
  void requestPdfMetaScan(const std::vector<BookItem>& books);
  void requestImageDecode(const std::string& key, int targetWidth = READER_PDF_TARGET_W);
  void closeBookResources(const std::string& bookId);

  // Returns decoded RGBA images ready for GPU upload; also optional PDF metadata updates
  struct PdfMetaUpdate {
    std::string bookId;
    int totalPages = 1;
    std::string title;
    std::string author;
    std::string coverImagePath;
    ColorRGBA thumbAmbientColor{56, 189, 248, 84};
    bool hasThumbAmbient = false;
    PdfMetaDetails pdfMeta;
    std::vector<PdfOutlineItem> pdfChapters;
  };
  void pollWorkerResults(std::vector<DecodedImage>& outImages,
                         std::vector<PdfMetaUpdate>& outPdfUpdates);

  static BatteryInfo readBatterySysfs();
  static void readSystemStats(SystemStats& ioStats);

  // Book stats helpers matching web bookStats.ts
  static std::vector<BookChapterEntry> getBookChapters(const BookItem& book);
  static void getCurrentChapterInfo(const BookItem& book,
                                    int& outChapterIdx,
                                    int& outTotalChapters,
                                    std::string& outTitle,
                                    bool twoPageSpread = false);
  static void getBookTextStats(const BookItem& book,
                               int64_t& outChars,
                               int64_t& outWords);
  static std::string formatFileSizeVi(int64_t bytes);
  static std::string formatReadingTimeVi(int64_t seconds);
  static std::string estimateRemainingTimeVi(const BookItem& book);
  static void splitFileLocation(const std::string& filePath,
                                std::string& outFileName,
                                std::string& outDir);
  static std::vector<FolderTab> buildFolderTabs(const std::vector<BookItem>& books,
                                                int& outFolderCount);

  const std::string& booksDir() const { return booksDir_; }
  const std::string& portDir() const { return portDir_; }

private:
  struct WorkerJob {
    enum class Kind { ThumbFile, CbzPage, PdfPage, PdfMeta, EpubImage };
    Kind kind = Kind::ThumbFile;
    std::string key;
    std::string bookId;
    std::string filePath;
    int pageIdx = 0;
    int targetWidth = 1040;
  };

  void workerLoop();
  std::vector<BookItem> scanBooksDirectory(const std::vector<BookItem>& prevCache);
  void writeThumbFile(const std::string& bookId,
                      const uint8_t* data,
                      size_t len,
                      std::string& outPath,
                      ColorRGBA* outAmbient = nullptr,
                      bool* outHasAmbient = nullptr);

  std::string portDir_;
  std::string booksDir_;
  std::string dataDir_;
  std::string thumbsDir_;
  std::string cacheFile_;
  std::string settingsFile_;
  std::string progressFile_;
  std::string backupProgressFile_;

  std::mutex indexMtx_;
  std::unordered_map<std::string, std::string> bookPathById_;
  std::unordered_map<std::string, std::vector<std::string>> cbzEntriesById_;
  std::unordered_map<std::string, std::vector<std::string>> epubImagesById_;

  std::mutex jobMtx_;
  std::condition_variable jobCv_;
  std::deque<WorkerJob> jobQueue_;
  std::atomic<bool> stopWorker_{false};
  std::thread workerThread_;

  std::mutex outMtx_;
  std::vector<DecodedImage> readyImages_;
  std::vector<PdfMetaUpdate> readyPdfUpdates_;
  std::mutex wakeMtx_;
  std::function<void()> wakeCallback_;
  std::mutex cacheFileMtx_;
};

} // namespace cozy
