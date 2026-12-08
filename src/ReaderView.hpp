#pragma once

#include "BookStore.hpp"
#include "Gfx.hpp"
#include "Types.hpp"
#include <string>
#include <vector>

namespace cozy {

struct ReaderRenderContext {
  const BookItem& book;
  const AppSettings& settings;
  bool showHud = false;
  bool quickMenuOpen = false;
  int quickMenuIndex = 0;
  bool tocOpen = false;
  TocTab tocTab = TocTab::Chapters;
  int tocIndex = 0;
  float zoomLevel = 1.0f;
  float panX = 0.0f;
  float panY = 0.0f;
  int turnAnimKey = 0;
  bool turnNext = true;
  int turnFromPage = 0;
  const std::string& clockText;
  BatteryInfo battery;
  const std::string& toastText;
  SystemStats sysStats;
  float timeSec = 0.0f;
};

class ReaderView {
public:
  ReaderView() = default;
  ~ReaderView();

  void shutdown(Gfx& gfx);
  void invalidateSpreadCache();
  void update(float dt, const ReaderRenderContext& ctx);
  void render(Gfx& gfx, BookStore& store, const ReaderRenderContext& ctx);
  bool isAnimating() const { return isActiveAnim_; }

private:
  enum class HAlign { Center = 0, FlushRight, FlushLeft };

  void renderSinglePage(NVGcontext* vg,
                        Gfx& gfx,
                        BookStore& store,
                        const BookItem& book,
                        const BookPage& page,
                        int pageNumDisplay,
                        float x,
                        float y,
                        float w,
                        float h,
                        const AppSettings& settings,
                        const ThemePalette& theme,
                        const ColorRGBA& imageBg,
                        HAlign hAlign,
                        bool compactVertical,
                        bool isPortrait,
                        bool showHud);

  void renderSpreadToFbo(Gfx& gfx,
                         BookStore& store,
                         NVGLUframebuffer*& fb,
                         int& fbW,
                         int& fbH,
                         const BookItem& book,
                         int pageIdx,
                         float w,
                         float h,
                         const AppSettings& settings,
                         const ThemePalette& theme,
                         const ColorRGBA& imageBg,
                         bool isPortrait,
                         bool showHud,
                         bool isImageBook);

  void drawPageCurl(NVGcontext* vg,
                    float w,
                    float h,
                    float rawT,
                    bool turnNext,
                    bool twoPageSpread,
                    const ColorRGBA& sheetColor,
                    bool darkMode,
                    int oldImg,
                    int newImg);

  ColorRGBA computeTargetImageBg(const Gfx& gfx,
                                 const BookItem& book,
                                 int pageIdx,
                                 const AppSettings& settings,
                                 const ThemePalette& theme,
                                 bool forOuter,
                                 bool& outEdgeFound) const;

  int ensureSepiaPaperTexture(NVGcontext* vg);

  NVGLUframebuffer* curFbo_ = nullptr;
  int curFboW_ = 0, curFboH_ = 0;
  std::string curCacheSig_;
  int sepiaPaperImg_ = 0;

  NVGLUframebuffer* oldFbo_ = nullptr;
  int oldFboW_ = 0, oldFboH_ = 0;

  NVGLUframebuffer* newFbo_ = nullptr;
  int newFboW_ = 0, newFboH_ = 0;

  int activeTurnKey_ = 0;
  float turnElapsed_ = 1.0f;
  bool turnRunning_ = false;
  bool turnNeedsCapture_ = false;
  int capturedFromPage_ = 0;
  int capturedToPage_ = 0;

  float animRotationDeg_ = 0.0f;
  float hudSlide_ = 0.0f; // 0 hidden, 1 visible
  float animZoom_ = 1.0f;
  float animPanX_ = 0.0f;
  float animPanY_ = 0.0f;
  float tocScrollY_ = 0.0f;
  float animEdgeR_ = 24.0f;
  float animEdgeG_ = 28.0f;
  float animEdgeB_ = 36.0f;
  float targetEdgeR_ = 24.0f;
  float targetEdgeG_ = 28.0f;
  float targetEdgeB_ = 36.0f;
  bool hasEdgeTarget_ = false;
  bool hasAnimEdge_ = false;
  std::string lastBookId_;
  bool isActiveAnim_ = false;
};

} // namespace cozy
