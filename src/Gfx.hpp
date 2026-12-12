#pragma once

#include "BookStore.hpp"
#include "Types.hpp"
#include <GLES2/gl2.h>
#include <nanovg.h>
#include <string>
#include <unordered_map>
#include <vector>

struct NVGLUframebuffer;

namespace cozy {

struct CardDrawSpec {
  const BookItem* book = nullptr;
  float centerX = LOGICAL_W * 0.5f;
  float centerY = LOGICAL_H * 0.5f;
  float cardW = 132.0f;
  float cardH = 176.0f;
  float cornerRadius = 8.0f;

  // 3D transform (matching CSS transform order: translate3d * rotateY * rotateZ * scale)
  float tx = 0.0f;
  float ty = 0.0f;
  float tz = 0.0f;
  float rotateYDeg = 0.0f;
  float rotateZDeg = 0.0f;
  float scale = 1.0f;
  float perspective = 1400.0f;
  float originX = 0.0f; // local pivot offset X (0 = center, -cardW/2 = left edge)

  float opacity = 1.0f;
  float brightness = 1.0f;
  bool isSelected = false;
  bool showProgress = true;

  // Ring & shadow
  float ringWidth = 1.0f;
  bool ringInset = false;
  ColorRGBA ringColor{255, 255, 255, 64};

  float glowRadius = 0.0f;
  float glowOffsetY = 0.0f;
  ColorRGBA glowColor{0, 0, 0, 0};

  // Floor reflection
  bool drawReflection = false;
  float reflectionOpacity = 0.9f;

  // Sort key
  float zOrder = 0.0f;
};

struct FontPaths {
  std::string baseDir;
};

class Gfx {
public:
  Gfx() = default;
  ~Gfx();

  bool init(const std::string& assetsFontsDir);
  void shutdown();

  NVGcontext* vg() const { return vg_; }
  int fbWidth() const { return fbWidth_; }
  int fbHeight() const { return fbHeight_; }
  float dpr() const { return static_cast<float>(fbWidth_) / LOGICAL_W; }

  void setViewportSize(int fbW, int fbH);

  // Image cache management (decoded by BookStore worker)
  void uploadDecodedImage(const DecodedImage& img);
  void invalidateBookImages(const std::string& bookId);
  void invalidateBookCover(const std::string& bookId);
  int getImageHandle(const std::string& key);
  bool getImageSize(const std::string& key, int& outW, int& outH);
  bool getImageEdgeColor(const std::string& key, ColorRGBA& outColor, bool cropped = false) const;
  bool getImageEdgeProfile(const std::string& key, PageEdgeProfile& outProfile, bool cropped = false) const;
  bool getImageCropBox(const std::string& key, PageCropBox& outCrop) const;

  // Ensure FBO cover texture exists for a book; returns GL texture ID (0 if failed)
  GLuint ensureBookCoverTexture(const BookItem& book);
  int ensureBookCoverImage(const BookItem& book);

  // 3D hardware-perspective textured card + flush SDF ring + glow + reflection
  void drawBookCards3D(const std::vector<CardDrawSpec>& cards,
                       float clipX = 0.0f,
                       float clipY = 0.0f,
                       float clipW = LOGICAL_W,
                       float clipH = LOGICAL_H);

  // Offscreen FBO management for Reader snapshots & PageCurl
  NVGLUframebuffer* createOrResizeFbo(NVGLUframebuffer* oldFb, int w, int h, bool linearNearest = false);
  void freeFbo(NVGLUframebuffer* fb);
  void drawTexturedQuad2D(GLuint tex,
                          float dstX,
                          float dstY,
                          float dstW,
                          float dstH,
                          float srcU0 = 0.0f,
                          float srcV0 = 0.0f,
                          float srcU1 = 1.0f,
                          float srcV1 = 1.0f,
                          float alpha = 1.0f);

  struct CurlMeshVertex {
    float x = 0.0f;
    float y = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
  };
  void drawCurlMesh2D(GLuint tex,
                      const CurlMeshVertex* verts,
                      const uint16_t* indices,
                      int indexCount,
                      float spreadW,
                      float spreadH,
                      float virtualW,
                      float virtualH,
                      float areaCenterX,
                      float areaCenterY,
                      float zoom,
                      float rotDeg,
                      float clipTop,
                      float clipBot,
                      ColorRGBA sheetColor,
                      float texAlpha,
                      float globalAlpha);

  // Global UI brightness & tone adjustment (does not affect book covers)
  void setUiDisplayAdjust(int brightness, int tone);
  NVGcolor ui(NVGcolor c) const;
  NVGcolor ui(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) const;
  NVGcolor ui(ColorRGBA c, float alphaMul = 1.0f) const;

  // Dynamic layout-aware pagination for text books (EPUB/TXT)
  static std::string makeTextLayoutSig(const AppSettings& settings, bool showHud);
  static int pageForCharOffset(const std::vector<BookPage>& pages, size_t targetOffset);
  bool reflowTextBook(BookItem& book, const AppSettings& settings, bool showHud);

  // Static helpers
  static NVGcolor toNvg(ColorRGBA c, float alphaMul = 1.0f);
  static float cubicBezier(float t, float x1, float y1, float x2, float y2);
  static float easeOut(float t);
  static float easeInOutSine(float t);

  static void drawFlushRect(NVGcontext* vg,
                            float x,
                            float y,
                            float w,
                            float h,
                            float r,
                            NVGcolor fill,
                            NVGcolor ring,
                            float ringWidth,
                            bool ringInset = true);

  static std::vector<std::string> wrapTextLines(NVGcontext* vg,
                                                const std::string& text,
                                                float maxWidth);
  static std::string truncateEllipsis(NVGcontext* vg,
                                      const std::string& text,
                                      float maxWidth);
  static void drawTextTruncated(NVGcontext* vg,
                                float x,
                                float y,
                                float maxWidth,
                                const std::string& text);

private:
  struct CachedImage {
    int nvgHandle = 0;
    int width = 0;
    int height = 0;
    uint64_t lastUsedTick = 0;
    ColorRGBA edgeColor{0x12, 0x16, 0x20, 255};
    bool hasEdgeColor = false;
    PageEdgeProfile edgeProfile;
    PageCropBox cropBox;
    PageEdgeProfile cropEdgeProfile;
  };

  struct CachedCoverFbo {
    NVGLUframebuffer* fb = nullptr;
    bool hadThumb = false;
    bool hadFavorite = false;
    uint64_t lastUsedTick = 0;
  };

  bool initShaders();
  void loadFonts(const std::string& fontsDir);
  void renderBookCoverToFbo(const BookItem& book, NVGLUframebuffer* fb, int w, int h);

  NVGcontext* vg_ = nullptr;
  int fbWidth_ = 1280;
  int fbHeight_ = 720;
  uint64_t tick_ = 1;
  int uiBrightness_ = 100;
  int uiTone_ = 0;

  // GLES2 3D card + glow shaders
  GLuint cardProg_ = 0;
  GLuint cardPosLoc_ = 0;
  GLuint cardUvLoc_ = 0;
  GLuint cardMatLoc_ = 0;
  GLuint cardTexLoc_ = 0;
  GLuint cardSizeLoc_ = 0;
  GLuint cardRadiusLoc_ = 0;
  GLuint cardRingWidthLoc_ = 0;
  GLuint cardRingInsetLoc_ = 0;
  GLuint cardRingColorLoc_ = 0;
  GLuint cardAlphaLoc_ = 0;
  GLuint cardBrightLoc_ = 0;
  GLuint cardProgressLoc_ = 0;
  GLuint cardProgressColorLoc_ = 0;
  GLuint cardIsReflLoc_ = 0;
  GLuint cardReflRatioLoc_ = 0;

  GLuint glowProg_ = 0;
  GLuint glowPosLoc_ = 0;
  GLuint glowLocalLoc_ = 0;
  GLuint glowSizeLoc_ = 0;
  GLuint glowRadiusLoc_ = 0;
  GLuint glowSpreadLoc_ = 0;
  GLuint glowColorLoc_ = 0;

  GLuint quadProg_ = 0;
  GLuint quadPosLoc_ = 0;
  GLuint quadUvLoc_ = 0;
  GLuint quadTexLoc_ = 0;
  GLuint quadAlphaLoc_ = 0;

  GLuint curlProg_ = 0;

  std::unordered_map<std::string, CachedImage> images_;
  std::unordered_map<std::string, CachedCoverFbo> coverFbos_;
};

} // namespace cozy
