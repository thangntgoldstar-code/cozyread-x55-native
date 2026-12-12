#include "ReaderView.hpp"
#include "Icons.hpp"
#define NANOVG_GLES2
#include <nanovg_gl.h>
#include <nanovg_gl_utils.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace cozy {

namespace {

float smoothStepDecay(float cur, float target, float speed, float dt) {
  float f = 1.0f - std::exp(-speed * dt);
  return cur + (target - cur) * f;
}

std::vector<std::string> splitWords(const std::string& s) {
  std::vector<std::string> out;
  std::istringstream iss(s);
  std::string w;
  while (iss >> w) out.push_back(std::move(w));
  return out;
}

std::string utf8FirstChar(const std::string& s, std::string& outRest) {
  if (s.empty()) {
    outRest.clear();
    return "";
  }
  unsigned char c = static_cast<unsigned char>(s[0]);
  size_t len = 1;
  if (c < 0x80) len = 1;
  else if ((c >> 5) == 0x6) len = 2;
  else if ((c >> 4) == 0xE) len = 3;
  else len = 4;
  len = std::min(len, s.size());
  outRest = s.substr(len);
  return s.substr(0, len);
}

struct Vec2 {
  float x, y;
};

Vec2 quadPt(Vec2 p0, Vec2 c, Vec2 p1, float t) {
  float inv = 1.0f - t;
  return {
    inv * inv * p0.x + 2.0f * inv * t * c.x + t * t * p1.x,
    inv * inv * p0.y + 2.0f * inv * t * c.y + t * t * p1.y
  };
}

Vec2 coonsPt(Vec2 fTop, Vec2 topCtrl, Vec2 tTop,
             Vec2 fBot, Vec2 botCtrl, Vec2 tBot,
             Vec2 foldCtrl, Vec2 outerCtrl,
             float s, float v) {
  Vec2 topS = quadPt(fTop, topCtrl, tTop, s);
  Vec2 botS = quadPt(fBot, botCtrl, tBot, s);
  Vec2 leftV = quadPt(fTop, foldCtrl, fBot, v);
  Vec2 rightV = quadPt(tTop, outerCtrl, tBot, v);
  float invS = 1.0f - s;
  float invV = 1.0f - v;
  Vec2 bil{
    invS * invV * fTop.x + s * invV * tTop.x + invS * v * fBot.x + s * v * tBot.x,
    invS * invV * fTop.y + s * invV * tTop.y + invS * v * fBot.y + s * v * tBot.y
  };
  return {
    invV * topS.x + v * botS.x + invS * leftV.x + s * rightV.x - bil.x,
    invV * topS.y + v * botS.y + invS * leftV.y + s * rightV.y - bil.y
  };
}

ColorRGBA sampleSeg(const ColorRGBA* segs, float t) {
  float s = std::clamp(t * static_cast<float>(PageEdgeProfile::kSegs) - 0.5f,
                       0.0f, static_cast<float>(PageEdgeProfile::kSegs - 1));
  int i0 = static_cast<int>(std::floor(s));
  int i1 = std::min(PageEdgeProfile::kSegs - 1, i0 + 1);
  float f = s - static_cast<float>(i0);
  return {
    static_cast<uint8_t>(std::llround(segs[i0].r + (segs[i1].r - segs[i0].r) * f)),
    static_cast<uint8_t>(std::llround(segs[i0].g + (segs[i1].g - segs[i0].g) * f)),
    static_cast<uint8_t>(std::llround(segs[i0].b + (segs[i1].b - segs[i0].b) * f)),
    255
  };
}

struct CurlGeometry {
  Vec2 fTop, fBot, tTop, tBot;
  Vec2 foldCtrl;
  float foldMidY = 0.0f;
  Vec2 topArchCtrl, outerCtrl, botArchCtrl;
  float p = 0.0f;
  float sheenFade = 1.0f;
  float singleFade = 1.0f;
};

CurlGeometry buildCurlGeometry(float w, float h, float rawT, bool turnNext, bool twoPageSpread) {
  CurlGeometry g;
  float p = Gfx::easeInOutSine(rawT);
  g.p = p;
  auto mx = [&](float x) -> float { return turnNext ? x : (w - x); };

  float pBot = std::min(1.0f, p + 0.34f * std::sin(NVG_PI * p));
  float pTop = std::max(0.0f, p - 0.22f * std::sin(NVG_PI * p));

  float tipBotX = twoPageSpread ? w * (1.0f - pBot) : w * (1.0f - pBot * 2.0f);
  float tipTopX = twoPageSpread ? w * (1.0f - pTop) : w * (1.0f - pTop * 2.0f);

  float crestBotX = std::max(twoPageSpread ? w * 0.5f : 0.0f, (w + tipBotX) * 0.5f);
  float crestTopX = std::max(twoPageSpread ? w * 0.5f : 0.0f, (w + tipTopX) * 0.5f);

  float liftBot = std::sin(pBot * NVG_PI) * (h * 0.125f);
  float liftTop = std::sin(pTop * NVG_PI) * (h * 0.04f);

  float tipBotY = h - liftBot;
  float tipTopY = liftTop;

  g.fTop = {mx(crestTopX), 0.0f};
  g.fBot = {mx(crestBotX), h};
  g.tTop = {mx(tipTopX), tipTopY};
  g.tBot = {mx(tipBotX), tipBotY};

  float foldMidX = (g.fTop.x + g.fBot.x) * 0.5f;
  g.foldMidY = h * 0.52f;
  g.foldCtrl = {foldMidX + (turnNext ? -1.0f : 1.0f) * std::sin(p * NVG_PI) * 10.0f, g.foldMidY};

  g.topArchCtrl = {mx((crestTopX + tipTopX) * 0.5f),
                   std::max(1.0f, tipTopY * 0.15f - std::sin(p * NVG_PI) * 4.0f)};
  g.outerCtrl = {mx((tipTopX + tipBotX) * 0.5f - std::sin(p * NVG_PI) * 12.0f),
                 (tipTopY + tipBotY) * 0.5f};
  g.botArchCtrl = {mx((tipBotX + crestBotX) * 0.5f - 6.0f),
                   std::min(h - 1.0f, h - liftBot * 0.2f)};

  g.sheenFade = rawT > 0.85f ? std::max(0.0f, 1.0f - (rawT - 0.85f) / 0.15f) : 1.0f;
  g.singleFade = (!twoPageSpread && rawT > 0.82f)
                     ? std::max(0.0f, 1.0f - (rawT - 0.82f) / 0.18f)
                     : 1.0f;
  return g;
}

void computeImageDestRect(int iw, int ih,
                          float x, float y, float w, float h,
                          bool flushLeft, bool flushRight,
                          float& outDx, float& outDy, float& outDw, float& outDh) {
  float padL = flushLeft ? 0.0f : 4.0f;
  float padR = flushRight ? 0.0f : 4.0f;
  float padY = 4.0f;
  float availW = std::max(1.0f, w - padL - padR);
  float availH = std::max(1.0f, h - padY * 2.0f);
  float sc = std::min(availW / std::max(1, iw), availH / std::max(1, ih));
  outDw = iw * sc;
  outDh = ih * sc;
  outDx = x + (w - outDw) * 0.5f;
  if (flushRight) outDx = x + w - outDw;
  else if (flushLeft) outDx = x;
  outDy = y + (h - outDh) * 0.5f;
}

bool isSmartCropAllowed(const BookItem& book) {
  return book.format == BookFormat::PDF || book.format == BookFormat::CBZ;
}

} // namespace

ReaderView::~ReaderView() {
  if (curFbo_) nvgluDeleteFramebuffer(curFbo_);
  if (oldFbo_) nvgluDeleteFramebuffer(oldFbo_);
  if (newFbo_) nvgluDeleteFramebuffer(newFbo_);
}

void ReaderView::shutdown(Gfx& gfx) {
  if (sepiaPaperImg_ > 0 && gfx.vg()) {
    nvgDeleteImage(gfx.vg(), sepiaPaperImg_);
    sepiaPaperImg_ = 0;
  }
  if (gfx.vg()) {
    for (auto& kv : edgeTexCache_) {
      if (kv.second.nvgImg > 0) nvgDeleteImage(gfx.vg(), kv.second.nvgImg);
    }
  }
  edgeTexCache_.clear();
  gfx.freeFbo(curFbo_); curFbo_ = nullptr;
  gfx.freeFbo(oldFbo_); oldFbo_ = nullptr;
  gfx.freeFbo(newFbo_); newFbo_ = nullptr;
}

int ReaderView::ensureEdgeFieldTex(NVGcontext* vg, const std::string& key, const PageEdgeProfile& prof) {
  if (!vg || key.empty() || !prof.valid) return 0;
  auto it = edgeTexCache_.find(key);
  if (it != edgeTexCache_.end()) {
    it->second.tick = ++edgeTexTick_;
    return it->second.nvgImg;
  }

  while (edgeTexCache_.size() >= 24) {
    auto oldest = edgeTexCache_.begin();
    for (auto jt = edgeTexCache_.begin(); jt != edgeTexCache_.end(); ++jt) {
      if (jt->second.tick < oldest->second.tick) oldest = jt;
    }
    if (oldest->second.nvgImg > 0) nvgDeleteImage(vg, oldest->second.nvgImg);
    edgeTexCache_.erase(oldest);
  }

  constexpr int N = 16;
  uint8_t rgba[N * N * 4];
  for (int y = 0; y < N; ++y) {
    float v = static_cast<float>(y) / static_cast<float>(N - 1);
    ColorRGBA cL = sampleSeg(prof.left, v);
    ColorRGBA cR = sampleSeg(prof.right, v);
    float dT = v;
    float dB = 1.0f - v;
    for (int x = 0; x < N; ++x) {
      float u = static_cast<float>(x) / static_cast<float>(N - 1);
      ColorRGBA cT = sampleSeg(prof.top, u);
      ColorRGBA cB = sampleSeg(prof.bottom, u);
      float dL = u;
      float dR = 1.0f - u;
      constexpr float eps = 0.0001f;
      float wT = 1.0f / (dT * dT + eps);
      float wB = 1.0f / (dB * dB + eps);
      float wL = 1.0f / (dL * dL + eps);
      float wR = 1.0f / (dR * dR + eps);
      float wSum = wT + wB + wL + wR;
      size_t idx = static_cast<size_t>(y * N + x) * 4;
      rgba[idx + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround((cT.r * wT + cB.r * wB + cL.r * wL + cR.r * wR) / wSum)), 0, 255));
      rgba[idx + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround((cT.g * wT + cB.g * wB + cL.g * wL + cR.g * wR) / wSum)), 0, 255));
      rgba[idx + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround((cT.b * wT + cB.b * wB + cL.b * wL + cR.b * wR) / wSum)), 0, 255));
      rgba[idx + 3] = 255;
    }
  }

  int handle = nvgCreateImageRGBA(vg, N, N, 0, rgba);
  if (handle > 0) {
    edgeTexCache_[key] = {handle, ++edgeTexTick_};
  }
  return handle;
}

void ReaderView::drawPageEdgeExtensionBg(NVGcontext* vg,
                                         Gfx& gfx,
                                         const BookPage& page,
                                         float rx,
                                         float ry,
                                         float rw,
                                         float rh,
                                         HAlign hAlign,
                                         const AppSettings& settings,
                                         const ThemePalette& theme,
                                         float padTop,
                                         float padBot,
                                         float alpha,
                                         float layoutWOverride,
                                         bool useAutoCrop) {
  if (rw <= 0.5f || rh <= 0.5f || alpha <= 0.005f) return;

  bool drewEdge = false;
  if (settings.imageBgEdgeMatch && page.isImagePage && !page.imageKey.empty()) {
    PageEdgeProfile prof;
    int iw = 1, ih = 1;
    PageCropBox crop;
    bool cropValid = useAutoCrop && gfx.getImageCropBox(page.imageKey, crop) && crop.valid;
    if (gfx.getImageEdgeProfile(page.imageKey, prof, cropValid) &&
        gfx.getImageSize(page.imageKey, iw, ih)) {
      std::string edgeKey = cropValid ? (page.imageKey + "#crop") : page.imageKey;
      int edgeTex = ensureEdgeFieldTex(vg, edgeKey, prof);
      if (edgeTex > 0) {
        int effW = cropValid ? std::max(1, static_cast<int>(std::round(iw * (crop.x1 - crop.x0)))) : iw;
        int effH = cropValid ? std::max(1, static_cast<int>(std::round(ih * (crop.y1 - crop.y0)))) : ih;
        float innerY = ry + padTop;
        float innerH = std::max(1.0f, rh - padTop - padBot);
        float slotW = (layoutWOverride > 0.0f) ? std::min(rw, layoutWOverride) : rw;
        float slotX = (layoutWOverride > 0.0f) ? (rx + (rw - slotW) * 0.5f) : rx;
        float dx = slotX, dy = innerY, dw = slotW, dh = innerH;
        computeImageDestRect(effW, effH, slotX, innerY, slotW, innerH,
                             hAlign == HAlign::FlushLeft,
                             hAlign == HAlign::FlushRight,
                             dx, dy, dw, dh);
        nvgSave(vg);
        nvgIntersectScissor(vg, rx, ry, rw, rh);
        NVGpaint pat = nvgImagePattern(vg, dx, dy, std::max(1.0f, dw), std::max(1.0f, dh),
                                       0.0f, edgeTex, alpha);
        nvgBeginPath(vg);
        nvgRect(vg, rx, ry, rw, rh);
        nvgFillPaint(vg, pat);
        nvgFill(vg);
        nvgRestore(vg);
        drewEdge = true;
      }
    }
  }

  if (!drewEdge) {
    nvgSave(vg);
    nvgIntersectScissor(vg, rx, ry, rw, rh);
    nvgBeginPath(vg);
    nvgRect(vg, rx, ry, rw, rh);
    nvgFillColor(vg, Gfx::toNvg(theme.pageBg, alpha));
    nvgFill(vg);
    if (settings.readerTheme == ReaderTheme::Sepia) {
      int paperTex = ensureSepiaPaperTexture(vg);
      if (paperTex > 0) {
        NVGpaint paperPat = nvgImagePattern(vg, 0, 0, 256.0f, 256.0f, 0.0f, paperTex, 0.85f * alpha);
        nvgBeginPath(vg);
        nvgRect(vg, rx, ry, rw, rh);
        nvgFillPaint(vg, paperPat);
        nvgFill(vg);
      }
    }
    nvgRestore(vg);
  }
}

int ReaderView::ensureSepiaPaperTexture(NVGcontext* vg) {
  if (sepiaPaperImg_ > 0) return sepiaPaperImg_;
  if (!vg) return 0;

  constexpr int W = 256;
  constexpr int H = 256;
  std::vector<uint8_t> rgba(static_cast<size_t>(W) * H * 4, 0);

  auto hashU32 = [](uint32_t x) -> uint32_t {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
  };
  auto valNoise = [&](int gx, int gy, int period, uint32_t seed) -> float {
    int wx = ((gx % period) + period) % period;
    int wy = ((gy % period) + period) % period;
    uint32_t h = hashU32(static_cast<uint32_t>(wx) * 73856093U ^
                         static_cast<uint32_t>(wy) * 19349663U ^ seed);
    return static_cast<float>(h & 0xFFFFU) / 65535.0f;
  };
  auto smoothNoise = [&](float x, float y, int period, uint32_t seed) -> float {
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    float fx = x - ix;
    float fy = y - iy;
    float ux = fx * fx * (3.0f - 2.0f * fx);
    float uy = fy * fy * (3.0f - 2.0f * fy);
    float a = valNoise(ix, iy, period, seed);
    float b = valNoise(ix + 1, iy, period, seed);
    float c = valNoise(ix, iy + 1, period, seed);
    float d = valNoise(ix + 1, iy + 1, period, seed);
    return (a + (b - a) * ux) * (1.0f - uy) + (c + (d - c) * ux) * uy;
  };

  std::vector<float> accumR(static_cast<size_t>(W) * H, 0.0f);
  std::vector<float> accumG(static_cast<size_t>(W) * H, 0.0f);
  std::vector<float> accumB(static_cast<size_t>(W) * H, 0.0f);
  std::vector<float> accumA(static_cast<size_t>(W) * H, 0.0f);

  for (int y = 0; y < H; ++y) {
    for (int x = 0; x < W; ++x) {
      float cloud = smoothNoise(x / 32.0f, y / 32.0f, 8, 101U) * 0.6f +
                    smoothNoise(x / 16.0f, y / 16.0f, 16, 202U) * 0.4f;
      float fine = static_cast<float>(hashU32(static_cast<uint32_t>(y * W + x) * 2654435761U) & 0xFFU) / 255.0f;
      float delta = (cloud - 0.5f) * 0.55f + (fine - 0.5f) * 0.45f;
      size_t p = static_cast<size_t>(y) * W + x;
      if (delta >= 0.0f) {
        accumR[p] = 255.0f;
        accumG[p] = 248.0f;
        accumB[p] = 232.0f;
        accumA[p] = delta * 14.0f;
      } else {
        accumR[p] = 104.0f;
        accumG[p] = 74.0f;
        accumB[p] = 38.0f;
        accumA[p] = (-delta) * 18.0f;
      }
    }
  }

  auto blendPixel = [&](int px, int py, float r, float g, float b, float a) {
    int wx = ((px % W) + W) % W;
    int wy = ((py % H) + H) % H;
    size_t idx = static_cast<size_t>(wy) * W + wx;
    float curA = accumA[idx] / 255.0f;
    float addA = std::clamp(a, 0.0f, 1.0f);
    float outA = curA + addA * (1.0f - curA);
    if (outA > 1e-4f) {
      accumR[idx] = (accumR[idx] * curA + r * addA * (1.0f - curA)) / outA;
      accumG[idx] = (accumG[idx] * curA + g * addA * (1.0f - curA)) / outA;
      accumB[idx] = (accumB[idx] * curA + b * addA * (1.0f - curA)) / outA;
      accumA[idx] = std::min(255.0f, outA * 255.0f);
    }
  };

  uint32_t rng = 0x9e3779b9U;
  auto nextRand = [&]() -> float {
    rng = hashU32(rng + 0x6d2b79f5U);
    return static_cast<float>(rng & 0xFFFFU) / 65535.0f;
  };

  for (int f = 0; f < 260; ++f) {
    float sx = nextRand() * W;
    float sy = nextRand() * H;
    float ang = nextRand() * 6.2831853f;
    float len = 4.0f + nextRand() * 11.0f;
    float curve = (nextRand() - 0.5f) * 0.55f;
    bool lightStrand = (f % 3 == 0);
    float sr = lightStrand ? 255.0f : 112.0f;
    float sg = lightStrand ? 250.0f : 78.0f;
    float sb = lightStrand ? 235.0f : 42.0f;
    float sa = lightStrand ? 0.045f : (0.032f + nextRand() * 0.026f);

    int steps = static_cast<int>(std::ceil(len * 1.6f));
    float cx = sx, cy = sy;
    for (int s = 0; s <= steps; ++s) {
      float t = static_cast<float>(s) / std::max(1, steps);
      float taper = std::sin(t * 3.1415926f);
      float aStep = sa * taper;
      int ix = static_cast<int>(std::floor(cx));
      int iy = static_cast<int>(std::floor(cy));
      float fx = cx - ix;
      float fy = cy - iy;
      blendPixel(ix, iy, sr, sg, sb, aStep * (1.0f - fx) * (1.0f - fy));
      blendPixel(ix + 1, iy, sr, sg, sb, aStep * fx * (1.0f - fy));
      blendPixel(ix, iy + 1, sr, sg, sb, aStep * (1.0f - fx) * fy);
      blendPixel(ix + 1, iy + 1, sr, sg, sb, aStep * fx * fy);
      float stepLen = len / std::max(1, steps);
      ang += curve / std::max(1, steps);
      cx += std::cos(ang) * stepLen;
      cy += std::sin(ang) * stepLen;
    }
  }

  for (size_t i = 0; i < static_cast<size_t>(W) * H; ++i) {
    uint8_t a = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(accumA[i])), 0, 255));
    float af = a / 255.0f;
    rgba[i * 4 + 0] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(accumR[i] * af)), 0, 255));
    rgba[i * 4 + 1] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(accumG[i] * af)), 0, 255));
    rgba[i * 4 + 2] = static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(accumB[i] * af)), 0, 255));
    rgba[i * 4 + 3] = a;
  }

  sepiaPaperImg_ = nvgCreateImageRGBA(vg, W, H, NVG_IMAGE_REPEATX | NVG_IMAGE_REPEATY, rgba.data());
  return sepiaPaperImg_;
}

void ReaderView::invalidateSpreadCache(bool cancelTurn) {
  curCacheSig_.clear();
  if (cancelTurn) {
    turnRunning_ = false;
    turnNeedsCapture_ = false;
    turnNeedsNewRefresh_ = false;
  } else if (turnRunning_) {
    turnNeedsNewRefresh_ = true;
  }
}

void ReaderView::update(float dt, const Gfx& gfx, const ReaderRenderContext& ctx) {
  if (lastBookId_ != ctx.book.id) {
    lastBookId_ = ctx.book.id;
    animRotationDeg_ = static_cast<float>(ctx.settings.rotation);
    hudSlide_ = ctx.showHud ? 1.0f : 0.0f;
    animZoom_ = ctx.zoomLevel;
    animPanX_ = ctx.panX;
    animPanY_ = ctx.panY;
    turnRunning_ = false;
    turnNeedsCapture_ = false;
    turnNeedsNewRefresh_ = false;
    activeTurnKey_ = ctx.turnAnimKey;
    curCacheSig_.clear();
    tocScrollY_ = 0.0f;
    hasEdgeTarget_ = false;
    hasAnimEdge_ = false;
    lateRevealAlpha_ = 1.0f;
    wasWaitingCurImg_ = false;
  }

  float rotDiff = static_cast<float>(ctx.settings.rotation) - animRotationDeg_;
  while (rotDiff > 180.0f) rotDiff -= 360.0f;
  while (rotDiff < -180.0f) rotDiff += 360.0f;
  animRotationDeg_ += rotDiff * (1.0f - std::exp(-18.0f * dt));
  if (std::fabs(rotDiff) < 0.1f) animRotationDeg_ = static_cast<float>(ctx.settings.rotation);

  hudSlide_ = smoothStepDecay(hudSlide_, ctx.showHud ? 1.0f : 0.0f, 18.0f, dt);
  if (std::fabs(hudSlide_ - (ctx.showHud ? 1.0f : 0.0f)) < 0.002f) {
    hudSlide_ = ctx.showHud ? 1.0f : 0.0f;
  }

  animZoom_ = smoothStepDecay(animZoom_, ctx.zoomLevel, 18.0f, dt);
  if (std::fabs(animZoom_ - ctx.zoomLevel) < 0.002f) animZoom_ = ctx.zoomLevel;
  animPanX_ = smoothStepDecay(animPanX_, ctx.panX, 18.0f, dt);
  if (std::fabs(animPanX_ - ctx.panX) < 0.1f) animPanX_ = ctx.panX;
  animPanY_ = smoothStepDecay(animPanY_, ctx.panY, 18.0f, dt);
  if (std::fabs(animPanY_ - ctx.panY) < 0.1f) animPanY_ = ctx.panY;

  if (ctx.turnAnimKey != activeTurnKey_ && ctx.turnAnimKey > 0) {
    activeTurnKey_ = ctx.turnAnimKey;
    int curIdx = std::clamp(ctx.book.currentPage, 0, std::max(0, static_cast<int>(ctx.book.pages.size()) - 1));
    int fromIdx = std::clamp(ctx.turnFromPage, 0, std::max(0, static_cast<int>(ctx.book.pages.size()) - 1));
    lateRevealAlpha_ = 1.0f;
    wasWaitingCurImg_ = false;
    turnNeedsNewRefresh_ = false;
    if (fromIdx != curIdx && ctx.settings.pageTurnMode != PageTurnMode::Instant) {
      turnRunning_ = true;
      turnNeedsCapture_ = true;
      turnElapsed_ = 0.0f;
      capturedFromPage_ = fromIdx;
      capturedToPage_ = curIdx;
    } else {
      turnRunning_ = false;
      turnNeedsCapture_ = false;
    }
  }

  if (turnRunning_) {
    float dur = ctx.settings.pageTurnMode == PageTurnMode::Curl
                    ? 0.45f
                    : ctx.settings.pageTurnMode == PageTurnMode::Fade
                          ? 0.60f
                          : 0.48f;
    turnElapsed_ += dt / dur;
    if (turnElapsed_ >= 1.0f) {
      turnElapsed_ = 1.0f;
      turnRunning_ = false;
    }
  }

  // Resolve outer fallback ambient & late decode reveal BEFORE stepping animations
  const ThemePalette& theme = getThemePalette(ctx.settings.readerTheme);
  int totalP = static_cast<int>(ctx.book.pages.size());
  int curIdx = totalP > 0 ? std::clamp(ctx.book.currentPage, 0, totalP - 1) : 0;
  bool twoUpShowing = ctx.settings.twoPageSpread && (curIdx > 0) && (curIdx + 1 < totalP);
  bool hasImagePage = (curIdx < totalP && ctx.book.pages[curIdx].isImagePage) ||
                      (twoUpShowing && ctx.book.pages[curIdx + 1].isImagePage);
  bool isImageBook = (ctx.book.format == BookFormat::CBZ || ctx.book.format == BookFormat::PDF || hasImagePage);

  if (isImageBook && !turnRunning_ && curIdx < totalP) {
    const BookPage& cp = ctx.book.pages[curIdx];
    PageEdgeProfile tmpProf;
    bool ready1 = !cp.isImagePage || cp.imageKey.empty() || gfx.getImageEdgeProfile(cp.imageKey, tmpProf);
    bool ready2 = !twoUpShowing || !ctx.book.pages[curIdx + 1].isImagePage ||
                  ctx.book.pages[curIdx + 1].imageKey.empty() ||
                  gfx.getImageEdgeProfile(ctx.book.pages[curIdx + 1].imageKey, tmpProf);
    bool curReady = ready1 && ready2;
    if (!curReady) {
      wasWaitingCurImg_ = true;
    } else if (wasWaitingCurImg_) {
      wasWaitingCurImg_ = false;
      lateRevealAlpha_ = 0.0f;
    }
  } else if (turnRunning_) {
    wasWaitingCurImg_ = false;
    lateRevealAlpha_ = 1.0f;
  }

  if (lateRevealAlpha_ < 1.0f) {
    lateRevealAlpha_ = std::min(1.0f, lateRevealAlpha_ + dt / 0.16f);
  }

  bool edgeFound = false;
  ColorRGBA rawEdgeBg = computeTargetImageBg(gfx, ctx.book, curIdx, ctx.settings, theme, true, edgeFound);
  if (isImageBook && ctx.settings.imageBgEdgeMatch && edgeFound) {
    targetEdgeR_ = rawEdgeBg.r;
    targetEdgeG_ = rawEdgeBg.g;
    targetEdgeB_ = rawEdgeBg.b;
    hasEdgeTarget_ = true;
    if (!hasAnimEdge_) {
      animEdgeR_ = targetEdgeR_;
      animEdgeG_ = targetEdgeG_;
      animEdgeB_ = targetEdgeB_;
      hasAnimEdge_ = true;
    }
    animEdgeR_ = smoothStepDecay(animEdgeR_, targetEdgeR_, 14.0f, dt);
    animEdgeG_ = smoothStepDecay(animEdgeG_, targetEdgeG_, 14.0f, dt);
    animEdgeB_ = smoothStepDecay(animEdgeB_, targetEdgeB_, 14.0f, dt);
    if (std::fabs(animEdgeR_ - targetEdgeR_) < 0.5f) animEdgeR_ = targetEdgeR_;
    if (std::fabs(animEdgeG_ - targetEdgeG_) < 0.5f) animEdgeG_ = targetEdgeG_;
    if (std::fabs(animEdgeB_ - targetEdgeB_) < 0.5f) animEdgeB_ = targetEdgeB_;
  } else {
    hasEdgeTarget_ = false;
  }

  float hudTarget = ctx.showHud ? 1.0f : 0.0f;
  bool animEdge = ctx.settings.imageBgEdgeMatch && hasEdgeTarget_ &&
                  (std::fabs(animEdgeR_ - targetEdgeR_) > 0.5f ||
                   std::fabs(animEdgeG_ - targetEdgeG_) > 0.5f ||
                   std::fabs(animEdgeB_ - targetEdgeB_) > 0.5f);
  isActiveAnim_ = turnRunning_ || animEdge || (lateRevealAlpha_ < 0.999f) ||
                  (std::fabs(animRotationDeg_ - static_cast<float>(ctx.settings.rotation)) > 0.05f) ||
                  (std::fabs(hudSlide_ - hudTarget) > 0.002f) ||
                  (std::fabs(animZoom_ - ctx.zoomLevel) > 0.002f) ||
                  (std::fabs(animPanX_ - ctx.panX) > 0.1f) ||
                  (std::fabs(animPanY_ - ctx.panY) > 0.1f);
}

ColorRGBA ReaderView::computeTargetImageBg(const Gfx& gfx,
                                           const BookItem& book,
                                           int pageIdx,
                                           const AppSettings& settings,
                                           const ThemePalette& theme,
                                           bool forOuter,
                                           bool& outEdgeFound) const {
  outEdgeFound = false;
  if (!settings.imageBgEdgeMatch) {
    return forOuter ? theme.bg : theme.pageBg;
  }

  int totalP = static_cast<int>(book.pages.size());
  if (totalP <= 0) {
    return forOuter ? theme.bg : theme.pageBg;
  }

  int safeIdx = std::clamp(pageIdx, 0, totalP - 1);
  const BookPage& p1 = book.pages[safeIdx];
  bool twoUp = settings.twoPageSpread && safeIdx > 0 && (safeIdx + 1 < totalP);

  ColorRGBA c1{}, c2{};
  bool useCrop = settings.smartAutoCrop && isSmartCropAllowed(book);
  bool ok1 = p1.isImagePage && !p1.imageKey.empty() && gfx.getImageEdgeColor(p1.imageKey, c1, useCrop);
  bool ok2 = twoUp && book.pages[safeIdx + 1].isImagePage &&
             !book.pages[safeIdx + 1].imageKey.empty() &&
             gfx.getImageEdgeColor(book.pages[safeIdx + 1].imageKey, c2, useCrop);

  if (ok1 && ok2) {
    outEdgeFound = true;
    return {
      static_cast<uint8_t>((static_cast<int>(c1.r) + c2.r) / 2),
      static_cast<uint8_t>((static_cast<int>(c1.g) + c2.g) / 2),
      static_cast<uint8_t>((static_cast<int>(c1.b) + c2.b) / 2),
      255
    };
  }
  if (ok1) {
    outEdgeFound = true;
    return c1;
  }
  if (ok2) {
    outEdgeFound = true;
    return c2;
  }

  return forOuter ? theme.bg : theme.pageBg;
}

void ReaderView::renderSinglePage(NVGcontext* vg,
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
                                  bool showHud) {
  nvgSave(vg);
  nvgScissor(vg, x, y, w, h);

  if (page.isImagePage || !page.imageKey.empty()) {
    bool isPdf = (book.format == BookFormat::PDF);
    bool useCrop = settings.smartAutoCrop && isSmartCropAllowed(book);
    PageCropBox crop;
    bool cropValid = useCrop && gfx.getImageCropBox(page.imageKey, crop) && crop.valid;
    drawPageEdgeExtensionBg(vg, gfx, page, x, y, w, h, hAlign, settings, theme, 0.0f, 0.0f, 1.0f, -1.0f, cropValid);

    ColorRGBA cornerCol = imageBg;
    PageEdgeProfile prof;
    if (settings.imageBgEdgeMatch && gfx.getImageEdgeProfile(page.imageKey, prof, cropValid)) {
      cornerCol = prof.bottom[PageEdgeProfile::kSegs - 1];
    }
    float lum = 0.299f * cornerCol.r + 0.587f * cornerCol.g + 0.114f * cornerCol.b;
    bool darkBg = (lum < 128.0f);

    int imgHandle = gfx.getImageHandle(page.imageKey);
    if (imgHandle > 0) {
      int iw = 1, ih = 1;
      gfx.getImageSize(page.imageKey, iw, ih);
      float cx0 = cropValid ? crop.x0 : 0.0f;
      float cy0 = cropValid ? crop.y0 : 0.0f;
      float cx1 = cropValid ? crop.x1 : 1.0f;
      float cy1 = cropValid ? crop.y1 : 1.0f;
      float cw = std::max(0.05f, cx1 - cx0);
      float ch = std::max(0.05f, cy1 - cy0);
      int effW = cropValid ? std::max(1, static_cast<int>(std::round(iw * cw))) : iw;
      int effH = cropValid ? std::max(1, static_cast<int>(std::round(ih * ch))) : ih;
      float dx = x, dy = y, dw = w, dh = h;
      computeImageDestRect(effW, effH, x, y, w, h,
                           hAlign == HAlign::FlushLeft,
                           hAlign == HAlign::FlushRight,
                           dx, dy, dw, dh);
      float patW = dw / cw;
      float patH = dh / ch;
      float patX = dx - cx0 * patW;
      float patY = dy - cy0 * patH;
      NVGpaint p = nvgImagePattern(vg, patX, patY, patW, patH, 0.0f, imgHandle, 1.0f);
      nvgBeginPath(vg);
      nvgRect(vg, dx, dy, dw, dh);
      nvgFillPaint(vg, p);
      nvgFill(vg);
    } else {
      store.requestImageDecode(page.imageKey,
                               isPdf ? BookStore::READER_PDF_TARGET_W
                                     : BookStore::READER_CBZ_TARGET_W);
      char loadMsg[64];
      std::snprintf(loadMsg, sizeof(loadMsg), "Đang mở trang %d...", pageNumDisplay);
      nvgFontFace(vg, "mono-semi");
      nvgFontSize(vg, 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, darkBg ? nvgRGBA(0x94, 0xa3, 0xb8, 255) : nvgRGBA(0x64, 0x74, 0x8b, 255));
      nvgText(vg, x + w * 0.5f, y + h * 0.5f, loadMsg, nullptr);
    }

    char numStr[32];
    std::snprintf(numStr, sizeof(numStr), "%d/%d", pageNumDisplay, book.totalPages);
    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 9.5f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BOTTOM);
    nvgFillColor(vg, darkBg ? nvgRGBA(255, 255, 255, 165) : nvgRGBA(15, 23, 42, 165));
    nvgText(vg, x + w - 10.0f, y + h - 8.0f, numStr, nullptr);

    nvgRestore(vg);
    return;
  }

  // Prose page background
  nvgBeginPath(vg);
  nvgRect(vg, x, y, w, h);
  nvgFillColor(vg, Gfx::toNvg(theme.pageBg));
  nvgFill(vg);
  if (settings.readerTheme == ReaderTheme::Sepia) {
    int paperTex = ensureSepiaPaperTexture(vg);
    if (paperTex > 0) {
      NVGpaint paperPat = nvgImagePattern(vg, 0, 0, 256.0f, 256.0f, 0.0f, paperTex, 1.0f);
      nvgBeginPath(vg);
      nvgRect(vg, x, y, w, h);
      nvgFillPaint(vg, paperPat);
      nvgFill(vg);
    }
  }

  float px = compactVertical ? 20.0f : 24.0f;
  float py = compactVertical ? 12.0f : 16.0f;
  float contentW = std::max(40.0f, w - px * 2.0f);

  // Header: Chapter & Format
  nvgFontFace(vg, "sans");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
  nvgFillColor(vg, Gfx::toNvg(theme.muted));
  std::string chapCut = Gfx::truncateEllipsis(vg, page.chapter, contentW - 44.0f);
  nvgText(vg, x + px, y + py + 9.0f, chapCut.c_str(), nullptr);

  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE);
  nvgText(vg, x + w - px, y + py + 9.0f, formatLabel(book.format), nullptr);

  float curY = y + py + 26.0f;
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
  if (!page.heading.empty()) {
    nvgFontFace(vg, "display");
    nvgFontSize(vg, compactVertical ? 14.0f : 16.0f);
    nvgFillColor(vg, Gfx::toNvg(theme.text));
    auto hLines = Gfx::wrapTextLines(vg, page.heading, contentW);
    for (const auto& hl : hLines) {
      nvgText(vg, x + px, curY + 13.0f, hl.c_str(), nullptr);
      curY += compactVertical ? 19.0f : 22.0f;
    }
    curY += compactVertical ? 4.0f : 8.0f;
  }

  float effFontSize = settings.fontSize *
                      (compactVertical ? 0.82f : (settings.twoPageSpread && !isPortrait ? 0.86f : 0.96f)) *
                      (showHud ? 0.92f : 1.0f);
  float lineH = effFontSize * (compactVertical ? std::min(1.48f, settings.lineHeight) : settings.lineHeight);
  const char* bodyFont = settings.fontSerif ? "serif" : "sans";

  float maxTextY = y + h - 30.0f;
  NVGcolor textColor = Gfx::toNvg(theme.text);
  nvgFillColor(vg, textColor);

  auto drawJustifiedLines = [&](const std::vector<std::string>& lines,
                                float startX,
                                float width,
                                bool continuesAfter) {
    nvgFontFace(vg, bodyFont);
    nvgFontSize(vg, effFontSize);
    for (size_t li = 0; li < lines.size(); ++li) {
      if (curY + lineH > maxTextY) break;
      bool isLast = (!continuesAfter) && (li + 1 == lines.size());
      auto words = splitWords(lines[li]);
      if (!isLast && words.size() > 3) {
        float totalWordsW = 0.0f;
        std::vector<float> ww(words.size());
        for (size_t wi = 0; wi < words.size(); ++wi) {
          float wb[4];
          nvgTextBounds(vg, 0, 0, words[wi].c_str(), nullptr, wb);
          ww[wi] = wb[2] - wb[0];
          totalWordsW += ww[wi];
        }
        float spaceW = std::min(effFontSize * 0.85f,
                                (width - totalWordsW) / static_cast<float>(words.size() - 1));
        float wx = startX;
        for (size_t wi = 0; wi < words.size(); ++wi) {
          nvgText(vg, wx, curY + effFontSize, words[wi].c_str(), nullptr);
          wx += ww[wi] + spaceW;
        }
      } else {
        nvgText(vg, startX, curY + effFontSize, lines[li].c_str(), nullptr);
      }
      curY += lineH;
    }
  };

  if (!page.laidOutParas.empty()) {
    for (size_t pIdx = 0; pIdx < page.laidOutParas.size(); ++pIdx) {
      const BookParaLine& lp = page.laidOutParas[pIdx];
      if (lp.lines.empty()) continue;

      if (lp.hasDropCap && !lp.dropCapChar.empty()) {
        float capSize = std::round(effFontSize * 1.65f);
        nvgFontFace(vg, "display-bold");
        nvgFontSize(vg, capSize);
        float cb[4]{};
        nvgTextBounds(vg, 0, 0, lp.dropCapChar.c_str(), nullptr, cb);
        float capW = (cb[2] - cb[0]) + 4.0f;
        nvgText(vg, x + px, curY + effFontSize + 2.0f, lp.dropCapChar.c_str(), nullptr);

        nvgFontFace(vg, bodyFont);
        nvgFontSize(vg, effFontSize);
        if (curY + lineH <= maxTextY) {
          std::vector<std::string> firstLineOnly = {lp.lines[0]};
          bool firstLineCont = (lp.lines.size() > 1) || lp.continuesAfter;
          drawJustifiedLines(firstLineOnly, x + px + capW, std::max(40.0f, contentW - capW), firstLineCont);
        }
        if (lp.lines.size() > 1) {
          std::vector<std::string> restLines(lp.lines.begin() + 1, lp.lines.end());
          drawJustifiedLines(restLines, x + px, contentW, lp.continuesAfter);
        }
      } else {
        drawJustifiedLines(lp.lines, x + px, contentW, lp.continuesAfter);
      }

      if (!lp.continuesAfter) {
        curY += compactVertical ? 5.0f : 10.0f;
      }
      if (curY > maxTextY) break;
    }
  } else {
    for (size_t pIdx = 0; pIdx < page.paragraphs.size(); ++pIdx) {
      const std::string& para = page.paragraphs[pIdx];
      bool hasDropCap = (pIdx == 0 && !page.heading.empty() && !compactVertical && para.size() > 1);

      if (hasDropCap) {
        std::string restText;
        std::string firstChar = utf8FirstChar(para, restText);
        float capSize = std::round(effFontSize * 1.65f);
        nvgFontFace(vg, "display-bold");
        nvgFontSize(vg, capSize);
        float cb[4];
        nvgTextBounds(vg, 0, 0, firstChar.c_str(), nullptr, cb);
        float capW = (cb[2] - cb[0]) + 4.0f;
        nvgText(vg, x + px, curY + effFontSize + 2.0f, firstChar.c_str(), nullptr);

        nvgFontFace(vg, bodyFont);
        nvgFontSize(vg, effFontSize);
        auto firstLines = Gfx::wrapTextLines(vg, restText, std::max(40.0f, contentW - capW));
        if (!firstLines.empty() && curY + lineH <= maxTextY) {
          nvgText(vg, x + px + capW, curY + effFontSize, firstLines[0].c_str(), nullptr);
          curY += lineH;
          if (firstLines.size() > 1) {
            std::string rem;
            for (size_t j = 1; j < firstLines.size(); ++j) {
              if (j > 1) rem += ' ';
              rem += firstLines[j];
            }
            auto restLines = Gfx::wrapTextLines(vg, rem, contentW);
            drawJustifiedLines(restLines, x + px, contentW, false);
          }
        }
      } else {
        nvgFontFace(vg, bodyFont);
        nvgFontSize(vg, effFontSize);
        auto lines = Gfx::wrapTextLines(vg, para, contentW);
        drawJustifiedLines(lines, x + px, contentW, false);
      }

      curY += compactVertical ? 5.0f : 10.0f;
      if (curY > maxTextY) break;
    }
  }

  // Footer
  float footerLineY = y + h - 24.0f;
  nvgBeginPath(vg);
  nvgMoveTo(vg, x + px, footerLineY);
  nvgLineTo(vg, x + w - px, footerLineY);
  nvgStrokeColor(vg, Gfx::toNvg(theme.gutter));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);

  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgFillColor(vg, Gfx::toNvg(theme.muted));
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_BASELINE);
  std::string titleCut = Gfx::truncateEllipsis(vg, book.title, contentW - 45.0f);
  nvgText(vg, x + px, y + h - 10.0f, titleCut.c_str(), nullptr);

  char numStr[32];
  std::snprintf(numStr, sizeof(numStr), "%d/%d", pageNumDisplay, book.totalPages);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_BASELINE);
  nvgText(vg, x + w - px, y + h - 10.0f, numStr, nullptr);

  nvgRestore(vg);
}

void ReaderView::renderSpreadToFbo(Gfx& gfx,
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
                                   bool isImageBook) {
  float dpr = gfx.dpr();
  int targetW = std::max(1, static_cast<int>(std::round(w * dpr)));
  int targetH = std::max(1, static_cast<int>(std::round(h * dpr)));
  if (!fb || fbW != targetW || fbH != targetH) {
    fb = gfx.createOrResizeFbo(fb, targetW, targetH);
    fbW = targetW;
    fbH = targetH;
  }
  if (!fb) return;

  NVGcontext* vg = gfx.vg();
  nvgluBindFramebuffer(fb);
  glViewport(0, 0, targetW, targetH);
  glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  nvgBeginFrame(vg, w, h, dpr);

  int totalP = static_cast<int>(book.pages.size());
  int safeIdx = totalP > 0 ? std::clamp(pageIdx, 0, totalP - 1) : 0;
  BookPage fallback;
  fallback.chapter = book.title;
  fallback.paragraphs = {"Đang mở nội dung sách..."};

  const BookPage& p1 = (safeIdx < totalP) ? book.pages[safeIdx] : fallback;
  bool hasP2 = (safeIdx + 1 < totalP);

  if (settings.twoPageSpread && safeIdx > 0 && hasP2) {
    const BookPage& p2 = book.pages[safeIdx + 1];
    if (isPortrait) {
      float halfH = h * 0.5f;
      renderSinglePage(vg, gfx, store, book, p1, safeIdx + 1, 0, 0, w, halfH,
                       settings, theme, imageBg, HAlign::Center, true, isPortrait, showHud);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, halfH);
      nvgLineTo(vg, w, halfH);
      nvgStrokeColor(vg, Gfx::toNvg(theme.gutter));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
      renderSinglePage(vg, gfx, store, book, p2, safeIdx + 2, 0, halfH, w, halfH,
                       settings, theme, imageBg, HAlign::Center, true, isPortrait, showHud);
    } else {
      float halfW = w * 0.5f;
      renderSinglePage(vg, gfx, store, book, p1, safeIdx + 1, 0, 0, halfW, h,
                       settings, theme, imageBg, HAlign::FlushRight, false, isPortrait, showHud);
      renderSinglePage(vg, gfx, store, book, p2, safeIdx + 2, halfW, 0, halfW, h,
                       settings, theme, imageBg, HAlign::FlushLeft, false, isPortrait, showHud);

      ColorRGBA avgCol = imageBg;
      PageEdgeProfile prof1, prof2;
      bool useCrop = settings.smartAutoCrop && isSmartCropAllowed(book);
      if (settings.imageBgEdgeMatch) {
        bool ok1 = p1.isImagePage && gfx.getImageEdgeProfile(p1.imageKey, prof1, useCrop);
        bool ok2 = p2.isImagePage && gfx.getImageEdgeProfile(p2.imageKey, prof2, useCrop);
        if (ok1 && ok2) {
          avgCol = {
            static_cast<uint8_t>((static_cast<int>(prof1.avg.r) + prof2.avg.r) / 2),
            static_cast<uint8_t>((static_cast<int>(prof1.avg.g) + prof2.avg.g) / 2),
            static_cast<uint8_t>((static_cast<int>(prof1.avg.b) + prof2.avg.b) / 2),
            255
          };
        } else if (ok1) {
          avgCol = prof1.avg;
        } else if (ok2) {
          avgCol = prof2.avg;
        }
      }
      float lum = 0.299f * avgCol.r + 0.587f * avgCol.g + 0.114f * avgCol.b;
      bool darkImg = (lum < 128.0f);
      NVGcolor spineCol = isImageBook ? (darkImg ? nvgRGBA(0, 0, 0, 72) : Gfx::toNvg(theme.gutter))
                                      : Gfx::toNvg(theme.gutter);

      NVGpaint gutterGrad = nvgLinearGradient(vg, halfW, 0, halfW + 14.0f, 0,
                                              spineCol, nvgRGBA(0, 0, 0, 0));
      nvgBeginPath(vg);
      nvgRect(vg, halfW, 0, 14.0f, h);
      nvgFillPaint(vg, gutterGrad);
      nvgFill(vg);

      nvgBeginPath(vg);
      nvgMoveTo(vg, halfW, 0);
      nvgLineTo(vg, halfW, h);
      nvgStrokeColor(vg, spineCol);
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
    }
  } else {
    float singleW = std::min(780.0f, w);
    float singleX = (w - singleW) * 0.5f;
    bool useCrop = settings.smartAutoCrop && isSmartCropAllowed(book);
    // Fill full spread width seamlessly with single page's extended edge field matching singleW dest rect
    drawPageEdgeExtensionBg(vg, gfx, p1, 0.0f, 0.0f, w, h, HAlign::Center, settings, theme, 0.0f, 0.0f, 1.0f, singleW, useCrop);
    renderSinglePage(vg, gfx, store, book, p1, safeIdx + 1, singleX, 0, singleW, h,
                     settings, theme, imageBg, HAlign::Center, false, isPortrait, showHud);
  }

  nvgEndFrame(vg);
  nvgluBindFramebuffer(nullptr);
}

void ReaderView::render(Gfx& gfx, BookStore& store, const ReaderRenderContext& ctx) {
  NVGcontext* vg = gfx.vg();
  const ThemePalette& theme = getThemePalette(ctx.settings.readerTheme);
  bool isPortrait = (ctx.settings.rotation == 90 || ctx.settings.rotation == 270);
  float virtualW = isPortrait ? LOGICAL_H : LOGICAL_W;
  float virtualH = isPortrait ? LOGICAL_W : LOGICAL_H;

  float hudTop = hudSlide_ * 40.0f;
  float hudBot = hudSlide_ * 44.0f;
  float spreadW = virtualW;
  float spreadH = std::max(40.0f, virtualH - hudTop - hudBot);

  int totalP = static_cast<int>(ctx.book.pages.size());
  int curIdx = totalP > 0 ? std::clamp(ctx.book.currentPage, 0, totalP - 1) : 0;
  bool twoUpShowing = ctx.settings.twoPageSpread && (curIdx > 0) && (curIdx + 1 < totalP);
  bool hasImagePage = (curIdx < totalP && ctx.book.pages[curIdx].isImagePage) ||
                      (twoUpShowing && ctx.book.pages[curIdx + 1].isImagePage);
  bool isImageBook = (ctx.book.format == BookFormat::CBZ || ctx.book.format == BookFormat::PDF || hasImagePage);
  bool isBookmarked =
      std::find(ctx.book.bookmarks.begin(), ctx.book.bookmarks.end(), curIdx) != ctx.book.bookmarks.end() ||
      (twoUpShowing && std::find(ctx.book.bookmarks.begin(), ctx.book.bookmarks.end(), curIdx + 1) != ctx.book.bookmarks.end());

  // Request prefetch of current & 2-pages-ahead in reverse priority (requestImageDecode pushes to front)
  for (int off : {-1, 3, 2, 1, 0}) {
    int pIdx = curIdx + off;
    if (pIdx >= 0 && pIdx < totalP && ctx.book.pages[pIdx].isImagePage) {
      if (gfx.getImageHandle(ctx.book.pages[pIdx].imageKey) == 0) {
        store.requestImageDecode(ctx.book.pages[pIdx].imageKey,
                                 ctx.book.format == BookFormat::PDF ? BookStore::READER_PDF_TARGET_W
                                                                    : BookStore::READER_CBZ_TARGET_W);
      }
    }
  }

  ColorRGBA resolvedOuterBg = theme.bg;
  if (isImageBook && ctx.settings.imageBgEdgeMatch && hasAnimEdge_) {
    resolvedOuterBg = {
      static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(animEdgeR_)), 0, 255)),
      static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(animEdgeG_)), 0, 255)),
      static_cast<uint8_t>(std::clamp(static_cast<int>(std::llround(animEdgeB_)), 0, 255)),
      255
    };
  }
  ColorRGBA fallbackSpreadBg = resolvedOuterBg;

  bool hasCurImg = (curIdx < totalP && ctx.book.pages[curIdx].isImagePage &&
                    gfx.getImageHandle(ctx.book.pages[curIdx].imageKey) > 0);
  bool hasNextImg = (curIdx + 1 < totalP && ctx.book.pages[curIdx + 1].isImagePage &&
                     gfx.getImageHandle(ctx.book.pages[curIdx + 1].imageKey) > 0);

  bool useCrop = ctx.settings.smartAutoCrop && isSmartCropAllowed(ctx.book);
  char sigBuf[208];
  std::snprintf(sigBuf, sizeof(sigBuf), "%s|%d|%d|%d|%d|%.1f|%d|%d|%d|%d|%.1f|%d|%d",
                ctx.book.id.c_str(), curIdx, static_cast<int>(ctx.settings.readerTheme),
                ctx.settings.fontSize, ctx.settings.twoPageSpread ? 1 : 0,
                static_cast<float>(ctx.settings.lineHeight), ctx.settings.fontSerif ? 1 : 0,
                ctx.settings.rotation, ctx.showHud ? 1 : 0,
                (hasCurImg ? 1 : 0) + (hasNextImg ? 2 : 0), spreadH,
                ctx.settings.imageBgEdgeMatch ? 1 : 0,
                useCrop ? 1 : 0);

  // Capture turning snapshots once when turn starts — each uses its OWN independent edge profile!
  if (turnRunning_ && turnNeedsCapture_) {
    turnNeedsCapture_ = false;
    turnNeedsNewRefresh_ = false;
    bool oldEdge = false;
    ColorRGBA oldPageBg = computeTargetImageBg(gfx, ctx.book, capturedFromPage_, ctx.settings, theme, false, oldEdge);
    ColorRGBA oldSpreadBg = (isImageBook && ctx.settings.imageBgEdgeMatch && oldEdge) ? oldPageBg : theme.pageBg;
    bool newEdge = false;
    ColorRGBA newPageBg = computeTargetImageBg(gfx, ctx.book, capturedToPage_, ctx.settings, theme, false, newEdge);
    ColorRGBA newSpreadBg = (isImageBook && ctx.settings.imageBgEdgeMatch && newEdge) ? newPageBg : theme.pageBg;

    renderSpreadToFbo(gfx, store, oldFbo_, oldFboW_, oldFboH_, ctx.book, capturedFromPage_,
                      spreadW, spreadH, ctx.settings, theme, oldSpreadBg, isPortrait, ctx.showHud, isImageBook);
    renderSpreadToFbo(gfx, store, newFbo_, newFboW_, newFboH_, ctx.book, capturedToPage_,
                      spreadW, spreadH, ctx.settings, theme, newSpreadBg, isPortrait, ctx.showHud, isImageBook);
  } else if (turnRunning_ && turnNeedsNewRefresh_) {
    turnNeedsNewRefresh_ = false;
    bool newEdge = false;
    ColorRGBA newPageBg = computeTargetImageBg(gfx, ctx.book, capturedToPage_, ctx.settings, theme, false, newEdge);
    ColorRGBA newSpreadBg = (isImageBook && ctx.settings.imageBgEdgeMatch && newEdge) ? newPageBg : theme.pageBg;
    renderSpreadToFbo(gfx, store, newFbo_, newFboW_, newFboH_, ctx.book, capturedToPage_,
                      spreadW, spreadH, ctx.settings, theme, newSpreadBg, isPortrait, ctx.showHud, isImageBook);
  }
  if (curCacheSig_ != sigBuf) {
    curCacheSig_ = sigBuf;
    renderSpreadToFbo(gfx, store, curFbo_, curFboW_, curFboH_, ctx.book, curIdx,
                      spreadW, spreadH, ctx.settings, theme, fallbackSpreadBg, isPortrait, ctx.showHud, isImageBook);
  }

  float areaCx = spreadW * 0.5f;
  float areaCy = hudTop + spreadH * 0.5f;

  auto drawRotatedOuterAndAreaBg = [&]() {
    NVGcolor outerBg = Gfx::toNvg(resolvedOuterBg);
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
    nvgFillColor(vg, outerBg);
    nvgFill(vg);

    nvgSave(vg);
    nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f);
    nvgRotate(vg, animRotationDeg_ * NVG_PI / 180.0f);
    nvgTranslate(vg, -virtualW * 0.5f, -virtualH * 0.5f);
    nvgScissor(vg, 0, 0, virtualW, virtualH);

    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, virtualW, virtualH);
    nvgFillColor(vg, outerBg);
    nvgFill(vg);

    // Draw split Left / Right edge-extension background across full virtual viewport [0..virtualW, 0..virtualH]
    // so top/bottom HUD strips & zoomed outer margins match the actual page edges seamlessly!
    if (isImageBook && ctx.settings.imageBgEdgeMatch && totalP > 0 && !turnRunning_) {
      float outerRevAlpha = Gfx::easeOut(lateRevealAlpha_);
      float zSpreadX = areaCx + animPanX_ - (spreadW * 0.5f) * animZoom_;
      float zSpreadY = areaCy + animPanY_ - (spreadH * 0.5f) * animZoom_;
      float zSpreadW = spreadW * animZoom_;
      float zSpreadH = spreadH * animZoom_;

      const BookPage& p1 = ctx.book.pages[curIdx];
      if (twoUpShowing) {
        const BookPage& p2 = ctx.book.pages[curIdx + 1];
        if (isPortrait) {
          float splitY = zSpreadY + zSpreadH * 0.5f;
          drawPageEdgeExtensionBg(vg, gfx, p1, 0, 0, virtualW, std::max(1.0f, splitY),
                                  HAlign::Center, ctx.settings, theme,
                                  zSpreadY, 0.0f, outerRevAlpha, -1.0f, useCrop);
          drawPageEdgeExtensionBg(vg, gfx, p2, 0, splitY, virtualW, std::max(1.0f, virtualH - splitY),
                                  HAlign::Center, ctx.settings, theme,
                                  0.0f, std::max(0.0f, virtualH - (zSpreadY + zSpreadH)), outerRevAlpha, -1.0f, useCrop);
        } else {
          float splitX = zSpreadX + zSpreadW * 0.5f;
          drawPageEdgeExtensionBg(vg, gfx, p1, 0, 0, std::max(1.0f, splitX), virtualH,
                                  HAlign::FlushRight, ctx.settings, theme,
                                  zSpreadY, std::max(0.0f, virtualH - (zSpreadY + zSpreadH)), outerRevAlpha, -1.0f, useCrop);
          drawPageEdgeExtensionBg(vg, gfx, p2, splitX, 0, std::max(1.0f, virtualW - splitX), virtualH,
                                  HAlign::FlushLeft, ctx.settings, theme,
                                  zSpreadY, std::max(0.0f, virtualH - (zSpreadY + zSpreadH)), outerRevAlpha, -1.0f, useCrop);
        }
      } else {
        float singleW = std::min(780.0f, spreadW) * animZoom_;
        drawPageEdgeExtensionBg(vg, gfx, p1, 0, 0, virtualW, virtualH,
                                HAlign::Center, ctx.settings, theme,
                                zSpreadY, std::max(0.0f, virtualH - (zSpreadY + zSpreadH)), outerRevAlpha, singleW, useCrop);
      }
    }

    nvgRestore(vg);
  };

  auto drawBookmarkRibbon = [&]() {
    if (!isBookmarked) return;
    float rx = spreadW - 20.0f - 16.0f;
    NVGpaint rib = nvgLinearGradient(vg, rx, 0, rx, 32.0f,
                                     nvgRGBA(0xe1, 0x1d, 0x48, 255),
                                     nvgRGBA(0xbe, 0x12, 0x3c, 255));
    nvgBeginPath(vg);
    nvgMoveTo(vg, rx, 0.0f);
    nvgLineTo(vg, rx + 16.0f, 0.0f);
    nvgLineTo(vg, rx + 16.0f, 32.0f);
    nvgLineTo(vg, rx + 8.0f, 38.0f);
    nvgLineTo(vg, rx, 32.0f);
    nvgClosePath(vg);
    nvgFillPaint(vg, rib);
    nvgFill(vg);
  };

  // Decide if 3D Curl needs the 3-step Pass1 -> GLES2 Coons Curl Mesh -> Pass2 pipeline
  bool useGlCurl = (turnRunning_ && oldFbo_ && newFbo_ && ctx.settings.pageTurnMode == PageTurnMode::Curl);
  bool fromTwoUp = ctx.settings.twoPageSpread && !isPortrait &&
                   (capturedFromPage_ > 0) && (capturedFromPage_ + 1 < totalP);
  bool toTwoUp = ctx.settings.twoPageSpread && !isPortrait &&
                 (capturedToPage_ > 0) && (capturedToPage_ + 1 < totalP);
  bool curlTwoP = fromTwoUp && toTwoUp;
  CurlGeometry curlGeo{};
  if (useGlCurl) {
    curlGeo = buildCurlGeometry(spreadW, spreadH, turnElapsed_, ctx.turnNext, curlTwoP);
    if (curlGeo.p <= 0.002f) {
      useGlCurl = false;
    }
  }

  // Pass 1: Begin main screen NanoVG frame
  glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  drawRotatedOuterAndAreaBg();

  nvgSave(vg);
  nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f);
  nvgRotate(vg, animRotationDeg_ * NVG_PI / 180.0f);
  nvgTranslate(vg, -virtualW * 0.5f, -virtualH * 0.5f);
  nvgScissor(vg, 0, 0, virtualW, virtualH);

  // BOOK READING AREA (Zoom + Pan inside [0, hudTop, spreadW, spreadH])
  nvgSave(vg);
  nvgScissor(vg, 0, hudTop, spreadW, spreadH);
  if ((!isImageBook || !ctx.settings.imageBgEdgeMatch) && ctx.settings.readerTheme == ReaderTheme::Sepia) {
    int paperTex = ensureSepiaPaperTexture(vg);
    if (paperTex > 0) {
      NVGpaint paperPat = nvgImagePattern(vg, 0, 0, 256.0f, 256.0f, 0.0f, paperTex, 0.9f);
      nvgBeginPath(vg);
      nvgRect(vg, 0, hudTop, spreadW, spreadH);
      nvgFillPaint(vg, paperPat);
      nvgFill(vg);
    }
  }

  nvgSave(vg);
  nvgTranslate(vg, areaCx + animPanX_, areaCy + animPanY_);
  nvgScale(vg, animZoom_, animZoom_);
  nvgTranslate(vg, -spreadW * 0.5f, -spreadH * 0.5f);

  if (useGlCurl) {
    bool twoP = curlTwoP;
    float lumCurl = 0.299f * resolvedOuterBg.r + 0.587f * resolvedOuterBg.g + 0.114f * resolvedOuterBg.b;
    bool darkCurl = isImageBook ? (lumCurl < 128.0f) : theme.isDark;

    // 1. Base Layer: OLD page snapshot
    {
      NVGpaint pat = nvgImagePattern(vg, 0, 0, spreadW, spreadH, 0.0f, oldFbo_->image, 1.0f);
      nvgBeginPath(vg);
      nvgRect(vg, 0, 0, spreadW, spreadH);
      nvgFillPaint(vg, pat);
      nvgFill(vg);
    }

    // 2. Uncovered NEW page behind fold crease + crease reveal shadow
    {
      nvgSave(vg);
      nvgBeginPath(vg);
      if (ctx.turnNext) {
        nvgMoveTo(vg, curlGeo.fTop.x, 0.0f);
        nvgLineTo(vg, spreadW, 0.0f);
        nvgLineTo(vg, spreadW, spreadH);
        nvgLineTo(vg, curlGeo.fBot.x, spreadH);
        nvgQuadTo(vg, curlGeo.foldCtrl.x, curlGeo.foldMidY, curlGeo.fTop.x, 0.0f);
      } else {
        nvgMoveTo(vg, 0.0f, 0.0f);
        nvgLineTo(vg, curlGeo.fTop.x, 0.0f);
        nvgQuadTo(vg, curlGeo.foldCtrl.x, curlGeo.foldMidY, curlGeo.fBot.x, spreadH);
        nvgLineTo(vg, 0.0f, spreadH);
      }
      nvgClosePath(vg);
      NVGpaint pat = nvgImagePattern(vg, 0, 0, spreadW, spreadH, 0.0f, newFbo_->image, 1.0f);
      nvgFillPaint(vg, pat);
      nvgFill(vg);

      if (curlGeo.sheenFade > 0.01f) {
        float fxAvg = (curlGeo.fTop.x + curlGeo.fBot.x) * 0.5f;
        float sSpan = ctx.turnNext ? 42.0f : -42.0f;
        NVGcolor c0 = darkCurl
                          ? nvgRGBA(0, 0, 0, static_cast<uint8_t>(255 * 0.26f * curlGeo.sheenFade))
                          : nvgRGBA(40, 28, 12, static_cast<uint8_t>(255 * 0.11f * curlGeo.sheenFade));
        NVGpaint revShadow = nvgLinearGradient(vg, fxAvg - (ctx.turnNext ? 4.0f : -4.0f), spreadH * 0.5f,
                                               fxAvg + sSpan, spreadH * 0.5f, c0, nvgRGBA(0, 0, 0, 0));
        nvgFillPaint(vg, revShadow);
        nvgFill(vg);
      }
      nvgRestore(vg);
    }

    // 3. Soft airborne drop shadow onto old page beneath lifted flap
    if (curlGeo.singleFade > 0.01f && curlGeo.sheenFade > 0.01f) {
      float shadowDx = ctx.turnNext ? -1.0f : 1.0f;
      nvgSave(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, curlGeo.fTop.x, curlGeo.fTop.y);
      nvgQuadTo(vg, curlGeo.topArchCtrl.x + shadowDx * 10.0f, curlGeo.topArchCtrl.y + 6.0f,
                curlGeo.tTop.x + shadowDx * 14.0f, curlGeo.tTop.y + 10.0f);
      nvgQuadTo(vg, curlGeo.outerCtrl.x + shadowDx * 18.0f, curlGeo.outerCtrl.y + 12.0f,
                curlGeo.tBot.x + shadowDx * 14.0f, curlGeo.tBot.y + 12.0f);
      nvgQuadTo(vg, curlGeo.botArchCtrl.x + shadowDx * 10.0f, curlGeo.botArchCtrl.y + 6.0f,
                curlGeo.fBot.x, curlGeo.fBot.y);
      nvgQuadTo(vg, curlGeo.foldCtrl.x, curlGeo.foldMidY, curlGeo.fTop.x, curlGeo.fTop.y);
      nvgClosePath(vg);

      float tipMidX = (curlGeo.tTop.x + curlGeo.tBot.x) * 0.5f;
      float tipMidY = (curlGeo.tTop.y + curlGeo.tBot.y) * 0.5f;
      NVGcolor endCol = darkCurl
                            ? nvgRGBA(0, 0, 0, static_cast<uint8_t>(255 * 0.30f * curlGeo.sheenFade * curlGeo.singleFade))
                            : nvgRGBA(30, 20, 10, static_cast<uint8_t>(255 * 0.12f * curlGeo.sheenFade * curlGeo.singleFade));
      NVGpaint dropGrad = nvgLinearGradient(vg, tipMidX + shadowDx * 18.0f, tipMidY + 10.0f,
                                            curlGeo.foldCtrl.x, curlGeo.foldMidY, nvgRGBA(0, 0, 0, 0), endCol);
      nvgFillPaint(vg, dropGrad);
      nvgFill(vg);
      nvgRestore(vg);
    }

    nvgRestore(vg);
    nvgRestore(vg);
    nvgRestore(vg);
    nvgEndFrame(vg);

    // Step 4A: GLES2 Coons-patch curved turning sheet mesh (zero vertical strips, zero gaps!)
    if (curlGeo.singleFade > 0.01f) {
      constexpr int S_STEPS = 24;
      constexpr int V_STEPS = 8;
      std::vector<Gfx::CurlMeshVertex> verts;
      std::vector<uint16_t> indices;
      verts.reserve((S_STEPS + 1) * (V_STEPS + 1));
      indices.reserve(S_STEPS * V_STEPS * 6);

      for (int vi = 0; vi <= V_STEPS; ++vi) {
        float v = static_cast<float>(vi) / V_STEPS;
        float vTex = 1.0f - v; // FBO is NVG_IMAGE_FLIPY: y=0 -> v=1, y=h -> v=0
        for (int si = 0; si <= S_STEPS; ++si) {
          float s = static_cast<float>(si) / S_STEPS;
          Vec2 pos = coonsPt(curlGeo.fTop, curlGeo.topArchCtrl, curlGeo.tTop,
                             curlGeo.fBot, curlGeo.botArchCtrl, curlGeo.tBot,
                             curlGeo.foldCtrl, curlGeo.outerCtrl, s, v);
          float uTex = twoP
                           ? (ctx.turnNext ? 0.5f * (1.0f - s) : 0.5f + 0.5f * s)
                           : (ctx.turnNext ? (1.0f - s) : s);
          verts.push_back({pos.x, pos.y, uTex, vTex});
        }
      }

      const int stride = S_STEPS + 1;
      for (int vi = 0; vi < V_STEPS; ++vi) {
        for (int si = 0; si < S_STEPS; ++si) {
          uint16_t i00 = static_cast<uint16_t>(vi * stride + si);
          uint16_t i10 = static_cast<uint16_t>(i00 + 1);
          uint16_t i01 = static_cast<uint16_t>((vi + 1) * stride + si);
          uint16_t i11 = static_cast<uint16_t>(i01 + 1);
          indices.push_back(i00);
          indices.push_back(i10);
          indices.push_back(i11);
          indices.push_back(i00);
          indices.push_back(i11);
          indices.push_back(i01);
        }
      }

      GLuint sheetTex = twoP ? newFbo_->texture : oldFbo_->texture;
      float texAlpha = twoP ? std::min(1.0f, 0.25f + curlGeo.p * 0.75f) : 0.09f;
      gfx.drawCurlMesh2D(sheetTex,
                         verts.data(),
                         indices.data(),
                         static_cast<int>(indices.size()),
                         spreadW, spreadH,
                         virtualW, virtualH,
                         areaCx + animPanX_, areaCy + animPanY_,
                         animZoom_, animRotationDeg_,
                         hudTop, hudTop + spreadH,
                         theme.curlBack,
                         texAlpha, curlGeo.singleFade);
    }

    // Pass 2: Resume NanoVG inside same rotated & zoomed context for cylindrical sheen, edge stroke & UI overlays
    glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
    nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

    nvgSave(vg);
    nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f);
    nvgRotate(vg, animRotationDeg_ * NVG_PI / 180.0f);
    nvgTranslate(vg, -virtualW * 0.5f, -virtualH * 0.5f);
    nvgScissor(vg, 0, 0, virtualW, virtualH);

    nvgSave(vg);
    nvgScissor(vg, 0, hudTop, spreadW, spreadH);
    nvgSave(vg);
    nvgTranslate(vg, areaCx + animPanX_, areaCy + animPanY_);
    nvgScale(vg, animZoom_, animZoom_);
    nvgTranslate(vg, -spreadW * 0.5f, -spreadH * 0.5f);

    if (curlGeo.singleFade > 0.01f && curlGeo.sheenFade > 0.01f) {
      auto traceSheet = [&]() {
        nvgBeginPath(vg);
        nvgMoveTo(vg, curlGeo.fTop.x, curlGeo.fTop.y);
        nvgQuadTo(vg, curlGeo.topArchCtrl.x, curlGeo.topArchCtrl.y, curlGeo.tTop.x, curlGeo.tTop.y);
        nvgQuadTo(vg, curlGeo.outerCtrl.x, curlGeo.outerCtrl.y, curlGeo.tBot.x, curlGeo.tBot.y);
        nvgQuadTo(vg, curlGeo.botArchCtrl.x, curlGeo.botArchCtrl.y, curlGeo.fBot.x, curlGeo.fBot.y);
        nvgQuadTo(vg, curlGeo.foldCtrl.x, curlGeo.foldMidY, curlGeo.fTop.x, curlGeo.fTop.y);
        nvgClosePath(vg);
      };

      float tipMidX = (curlGeo.tTop.x + curlGeo.tBot.x) * 0.5f;
      float tipMidY = (curlGeo.tTop.y + curlGeo.tBot.y) * 0.5f;
      NVGcolor hi = darkCurl
                        ? nvgRGBA(255, 255, 255, static_cast<uint8_t>(255 * 0.12f * curlGeo.sheenFade * curlGeo.singleFade * 0.78f))
                        : nvgRGBA(255, 255, 255, static_cast<uint8_t>(255 * 0.36f * curlGeo.sheenFade * curlGeo.singleFade * 0.78f));
      NVGcolor sh = darkCurl
                        ? nvgRGBA(0, 0, 0, static_cast<uint8_t>(255 * 0.28f * curlGeo.sheenFade * curlGeo.singleFade * 0.78f))
                        : nvgRGBA(60, 42, 20, static_cast<uint8_t>(255 * 0.12f * curlGeo.sheenFade * curlGeo.singleFade * 0.78f));
      float midX = tipMidX + (curlGeo.foldCtrl.x - tipMidX) * 0.38f;
      float midY = tipMidY + (curlGeo.foldMidY - tipMidY) * 0.38f;
      traceSheet();
      NVGpaint highlightGrad = nvgLinearGradient(vg, tipMidX, tipMidY, midX, midY,
                                                 nvgRGBA(255, 255, 255, 0), hi);
      nvgFillPaint(vg, highlightGrad);
      nvgFill(vg);

      float midX2 = tipMidX + (curlGeo.foldCtrl.x - tipMidX) * 0.76f;
      float midY2 = tipMidY + (curlGeo.foldMidY - tipMidY) * 0.76f;
      traceSheet();
      NVGpaint bendGrad = nvgLinearGradient(vg, midX2, midY2, curlGeo.foldCtrl.x, curlGeo.foldMidY,
                                            nvgRGBA(0, 0, 0, 0), sh);
      nvgFillPaint(vg, bendGrad);
      nvgFill(vg);

      // Delicate paper edge stroke
      traceSheet();
      nvgStrokeColor(vg, darkCurl
                             ? nvgRGBA(255, 255, 255, static_cast<uint8_t>(255 * 0.14f * curlGeo.sheenFade * curlGeo.singleFade * 0.85f))
                             : nvgRGBA(110, 85, 55, static_cast<uint8_t>(255 * 0.16f * curlGeo.sheenFade * curlGeo.singleFade * 0.85f)));
      nvgStrokeWidth(vg, 0.9f);
      nvgStroke(vg);

      if (twoP) {
        NVGcolor cMid = darkCurl
                            ? nvgRGBA(0, 0, 0, static_cast<uint8_t>(255 * 0.28f * curlGeo.sheenFade * 0.8f))
                            : nvgRGBA(60, 42, 20, static_cast<uint8_t>(255 * 0.11f * curlGeo.sheenFade * 0.8f));
        NVGpaint gL = nvgLinearGradient(vg, spreadW * 0.5f - 12.0f, 0, spreadW * 0.5f, 0, nvgRGBA(0, 0, 0, 0), cMid);
        nvgBeginPath(vg);
        nvgRect(vg, spreadW * 0.5f - 12.0f, 0, 12.0f, spreadH);
        nvgFillPaint(vg, gL);
        nvgFill(vg);

        NVGpaint gR = nvgLinearGradient(vg, spreadW * 0.5f, 0, spreadW * 0.5f + 12.0f, 0, cMid, nvgRGBA(0, 0, 0, 0));
        nvgBeginPath(vg);
        nvgRect(vg, spreadW * 0.5f, 0, 12.0f, spreadH);
        nvgFillPaint(vg, gR);
        nvgFill(vg);
      }
    }

    drawBookmarkRibbon();
    nvgRestore(vg);
    nvgRestore(vg);
  } else {
    if (turnRunning_ && oldFbo_ && newFbo_) {
      if (ctx.settings.pageTurnMode == PageTurnMode::Curl) {
        // Early frame (p <= 0.002f): draw base old page
        NVGpaint pat = nvgImagePattern(vg, 0, 0, spreadW, spreadH, 0.0f, oldFbo_->image, 1.0f);
        nvgBeginPath(vg);
        nvgRect(vg, 0, 0, spreadW, spreadH);
        nvgFillPaint(vg, pat);
        nvgFill(vg);
      } else if (ctx.settings.pageTurnMode == PageTurnMode::Fade) {
        float p = Gfx::easeOut(turnElapsed_);
        NVGpaint pOld = nvgImagePattern(vg, 0, 0, spreadW, spreadH, 0.0f, oldFbo_->image, 1.0f);
        nvgBeginPath(vg);
        nvgRect(vg, 0, 0, spreadW, spreadH);
        nvgFillPaint(vg, pOld);
        nvgFill(vg);
        NVGpaint pNew = nvgImagePattern(vg, 0, 0, spreadW, spreadH, 0.0f, newFbo_->image, p);
        nvgBeginPath(vg);
        nvgRect(vg, 0, 0, spreadW, spreadH);
        nvgFillPaint(vg, pNew);
        nvgFill(vg);
      } else if (ctx.settings.pageTurnMode == PageTurnMode::Slide) {
        float p = Gfx::cubicBezier(turnElapsed_, 0.22f, 1.0f, 0.36f, 1.0f);
        float oldOffX = (ctx.turnNext ? -spreadW : spreadW) * p;
        float newOffX = (ctx.turnNext ? spreadW : -spreadW) * (1.0f - p);
        NVGpaint pOld = nvgImagePattern(vg, oldOffX, 0, spreadW, spreadH, 0.0f, oldFbo_->image, 1.0f);
        nvgBeginPath(vg);
        nvgRect(vg, oldOffX, 0, spreadW, spreadH);
        nvgFillPaint(vg, pOld);
        nvgFill(vg);

        NVGpaint pNew = nvgImagePattern(vg, newOffX, 0, spreadW, spreadH, 0.0f, newFbo_->image, 1.0f);
        nvgBeginPath(vg);
        nvgRect(vg, newOffX, 0, spreadW, spreadH);
        nvgFillPaint(vg, pNew);
        nvgFill(vg);

        float seamAlpha = 0.20f * (1.0f - p);
        if (seamAlpha > 0.005f) {
          float seamX = ctx.turnNext ? newOffX : (newOffX + spreadW);
          float shDir = ctx.turnNext ? -18.0f : 18.0f;
          NVGpaint seamGrad = nvgLinearGradient(
              vg, seamX, 0, seamX + shDir, 0,
              nvgRGBA(0, 0, 0, static_cast<uint8_t>(std::round(seamAlpha * 255.0f))),
              nvgRGBA(0, 0, 0, 0));
          nvgBeginPath(vg);
          nvgRect(vg, std::min(seamX, seamX + shDir), 0, std::fabs(shDir), spreadH);
          nvgFillPaint(vg, seamGrad);
          nvgFill(vg);
        }
      }
    } else if (curFbo_) {
      float revAlpha = Gfx::easeOut(lateRevealAlpha_);
      if (revAlpha < 0.995f) {
        nvgBeginPath(vg);
        nvgRect(vg, 0, 0, spreadW, spreadH);
        nvgFillColor(vg, Gfx::toNvg(theme.pageBg));
        nvgFill(vg);
      }
      NVGpaint pat = nvgImagePattern(vg, 0, 0, spreadW, spreadH, 0.0f, curFbo_->image, revAlpha);
      nvgBeginPath(vg);
      nvgRect(vg, 0, 0, spreadW, spreadH);
      nvgFillPaint(vg, pat);
      nvgFill(vg);
    }

    drawBookmarkRibbon();
    nvgRestore(vg);
    nvgRestore(vg);
  }

  // TOP & BOTTOM HUD BARS (slide vertically with hudSlide_)
  if (hudSlide_ > 0.01f) {
    float ty = -40.0f * (1.0f - hudSlide_);
    nvgSave(vg);
    nvgGlobalAlpha(vg, hudSlide_);

    // Top bar (h=40, px=12)
    nvgBeginPath(vg);
    nvgRect(vg, 0, ty, virtualW, 40.0f);
    nvgFillColor(vg, gfx.ui(2, 6, 23, 230));
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgMoveTo(vg, 0, ty + 39.5f);
    nvgLineTo(vg, virtualW, ty + 39.5f);
    nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    // Left: [B] Library + title + format + chapter
    float cyT = ty + 20.0f;
    Gfx::drawFlushRect(vg, 12.0f, ty + 9.0f, 44.0f, 22.0f, 4.0f,
                       gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
    nvgFontFace(vg, "mono-semi");
    nvgFontSize(vg, 10.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, 18.0f, cyT, "[B]", nullptr);
    drawIcon(vg, IconId::Library, 39.0f, cyT - 6.0f, 12.0f, gfx.ui(125, 211, 252, 255));

    // Right status controls: Battery, Clock, [L2+R2] Bookmark, [X] 2P/1P, [A] Rot°
    float rxT = virtualW - 12.0f;
    // Battery
    {
      int safeLvl = std::clamp(ctx.battery.level, 0, 100);
      NVGcolor bCol = ctx.battery.charging ? gfx.ui(125, 211, 252, 255)
                      : safeLvl <= 15      ? gfx.ui(251, 113, 133, 255)
                      : safeLvl <= 30      ? gfx.ui(252, 211, 77, 255)
                                           : gfx.ui(110, 231, 183, 255);
      char bStr[16];
      std::snprintf(bStr, sizeof(bStr), "%d%%", safeLvl);
      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 10.0f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, bCol);
      nvgText(vg, rxT, cyT, bStr, nullptr);
      float bb[4];
      nvgTextBounds(vg, 0, 0, bStr, nullptr, bb);
      float bw = bb[2] - bb[0];
      IconId bic = ctx.battery.charging ? IconId::BatteryCharging
                   : safeLvl <= 15      ? IconId::BatteryWarning
                   : safeLvl <= 30      ? IconId::BatteryLow
                   : safeLvl <= 74      ? IconId::BatteryMedium
                                        : IconId::BatteryFull;
      drawIcon(vg, bic, rxT - bw - 18.0f, cyT - 7.0f, 14.0f, bCol);
      rxT -= bw + 26.0f;
    }

    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 10.0f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, rxT, cyT, ctx.clockText.c_str(), nullptr);
    float clkb[4];
    nvgTextBounds(vg, 0, 0, ctx.clockText.c_str(), nullptr, clkb);
    rxT -= (clkb[2] - clkb[0]) + 8.0f;

    // [L2+R2] button
    float bmW = 64.0f;
    rxT -= bmW;
    Gfx::drawFlushRect(vg, rxT, ty + 10.0f, bmW, 20.0f, 4.0f,
                       isBookmarked ? gfx.ui(244, 63, 94, 38) : nvgRGBA(0, 0, 0, 0),
                       nvgRGBA(0, 0, 0, 0), 0.0f);
    NVGcolor bmCol = isBookmarked ? gfx.ui(251, 113, 133, 255) : gfx.ui(203, 213, 225, 255);
    drawIcon(vg, IconId::Bookmark, rxT + 6.0f, cyT - 6.0f, 12.0f, bmCol);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, bmCol);
    nvgText(vg, rxT + 22.0f, cyT, "[L2+R2]", nullptr);
    rxT -= 8.0f;

    // [X] 2P / 1P
    float lyW = 48.0f;
    rxT -= lyW;
    bool twoP = ctx.settings.twoPageSpread;
    Gfx::drawFlushRect(vg, rxT, ty + 10.0f, lyW, 20.0f, 4.0f,
                       twoP ? gfx.ui(16, 185, 129, 38) : nvgRGBA(0, 0, 0, 0),
                       nvgRGBA(0, 0, 0, 0), 0.0f);
    NVGcolor lyCol = twoP ? gfx.ui(110, 231, 183, 255) : gfx.ui(203, 213, 225, 255);
    drawIcon(vg, IconId::BookOpen, rxT + 6.0f, cyT - 6.0f, 12.0f, lyCol);
    nvgFillColor(vg, lyCol);
    nvgText(vg, rxT + 21.0f, cyT, twoP ? "[X] 2P" : "[X] 1P", nullptr);
    rxT -= 8.0f;

    // [A] Rot°
    char rotBuf[24];
    std::snprintf(rotBuf, sizeof(rotBuf), "[A] %d°", ctx.settings.rotation);
    float rotW = 54.0f;
    rxT -= rotW;
    Gfx::drawFlushRect(vg, rxT, ty + 10.0f, rotW, 20.0f, 4.0f,
                       gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
    drawIcon(vg, IconId::RotateCw, rxT + 6.0f, cyT - 6.0f, 12.0f, gfx.ui(252, 211, 77, 255));
    nvgFillColor(vg, gfx.ui(252, 211, 77, 255));
    nvgText(vg, rxT + 21.0f, cyT, rotBuf, nullptr);
    rxT -= 10.0f;

    // Left title + format (+ chapter if landscape)
    float titleLeft = 64.0f;
    float availTitle = std::max(40.0f, rxT - titleLeft);
    nvgFontFace(vg, "sans-semi");
    nvgFontSize(vg, 12.0f);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    float maxTitleW = isPortrait ? (availTitle - 36.0f) : std::min(availTitle * 0.45f, 220.0f);
    std::string tCut = Gfx::truncateEllipsis(vg, ctx.book.title, maxTitleW);
    nvgText(vg, titleLeft, cyT, tCut.c_str(), nullptr);
    float tb[4];
    nvgTextBounds(vg, 0, 0, tCut.c_str(), nullptr, tb);
    float cxPos = titleLeft + (tb[2] - tb[0]) + 8.0f;

    nvgFontFace(vg, "mono-semi");
    nvgFontSize(vg, 9.5f);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 178));
    nvgText(vg, cxPos, cyT, formatLabel(ctx.book.format), nullptr);
    cxPos += 30.0f;

    if (!isPortrait && cxPos + 30.0f < rxT && curIdx < totalP) {
      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 11.5f);
      nvgFillColor(vg, gfx.ui(100, 116, 139, 255));
      nvgText(vg, cxPos, cyT, "·", nullptr);
      cxPos += 10.0f;
      nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
      Gfx::drawTextTruncated(vg, cxPos, cyT, rxT - cxPos, ctx.book.pages[curIdx].chapter);
    }

    // BOTTOM STATUS BAR (h=44, px=12)
    float by = virtualH - 44.0f * hudSlide_;
    nvgBeginPath(vg);
    nvgRect(vg, 0, by, virtualW, 44.0f);
    nvgFillColor(vg, gfx.ui(2, 6, 23, 235));
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgMoveTo(vg, 0, by + 0.5f);
    nvgLineTo(vg, virtualW, by + 0.5f);
    nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    float cyB = by + 22.0f;
    int displayedEndPage = twoUpShowing ? std::min(ctx.book.totalPages, curIdx + 2)
                                        : std::min(ctx.book.totalPages, curIdx + 1);
    int pct = static_cast<int>(std::round((static_cast<float>(displayedEndPage) /
                                           std::max(1, ctx.book.totalPages)) *
                                          100.0f));
    char pgStr[32], pctStr[16];
    if (twoUpShowing) {
      std::snprintf(pgStr, sizeof(pgStr), "%d-%d/%d", curIdx + 1, displayedEndPage, ctx.book.totalPages);
    } else {
      std::snprintf(pgStr, sizeof(pgStr), "%d/%d", displayedEndPage, ctx.book.totalPages);
    }
    std::snprintf(pctStr, sizeof(pctStr), "(%d%%)", pct);

    nvgFontFace(vg, "mono-semi");
    nvgFontSize(vg, 10.5f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, 12.0f, cyB, pgStr, nullptr);
    float pb[4];
    nvgTextBounds(vg, 0, 0, pgStr, nullptr, pb);
    float pctX = 12.0f + (pb[2] - pb[0]) + 6.0f;
    nvgFontFace(vg, "mono");
    nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
    nvgText(vg, pctX, cyB, pctStr, nullptr);
    nvgTextBounds(vg, 0, 0, pctStr, nullptr, pb);
    float sliderStart = pctX + (pb[2] - pb[0]) + 10.0f;

    // Right buttons: [Select]+EyeOff, [Start]+Sliders, [Y]+List, [R3]+ZoomIn
    float rxB = virtualW - 12.0f;
    auto drawBotBtn = [&](const char* lbl, IconId ic, NVGcolor icCol, bool highlight) {
      nvgFontFace(vg, "mono-semi");
      nvgFontSize(vg, 10.0f);
      float lb[4];
      nvgTextBounds(vg, 0, 0, lbl, nullptr, lb);
      float btnW = 12.0f + (lb[2] - lb[0]) + 12.0f + 4.0f;
      rxB -= btnW;
      Gfx::drawFlushRect(vg, rxB, by + 11.0f, btnW, 22.0f, 4.0f,
                         highlight ? gfx.ui(14, 165, 233, 51) : gfx.ui(255, 255, 255, 20),
                         highlight ? gfx.ui(56, 189, 248, 102) : nvgRGBA(0, 0, 0, 0),
                         highlight ? 1.0f : 0.0f, true);
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, highlight ? gfx.ui(186, 230, 253, 255) : gfx.ui(226, 232, 240, 255));
      nvgText(vg, rxB + 6.0f, cyB, lbl, nullptr);
      drawIcon(vg, ic, rxB + 6.0f + (lb[2] - lb[0]) + 4.0f, cyB - 6.0f, 12.0f, icCol);
      rxB -= 6.0f;
    };

    drawBotBtn("[Select]", IconId::EyeOff,            gfx.ui(125, 211, 252, 255), true);
    drawBotBtn("[Start]",  IconId::SlidersHorizontal, gfx.ui(252, 211, 77, 255),  false);
    drawBotBtn("[Y]",      IconId::List,              gfx.ui(110, 231, 183, 255), false);
    if (ctx.zoomLevel > 1.0f) {
      char zStr[24];
      std::snprintf(zStr, sizeof(zStr), "[R3] %d%%", static_cast<int>(std::round(ctx.zoomLevel * 100)));
      drawBotBtn(zStr, IconId::ZoomIn, gfx.ui(125, 211, 252, 255), false);
    } else {
      drawBotBtn("[R3]", IconId::ZoomIn, gfx.ui(125, 211, 252, 255), false);
    }

    // Progress slider bar
    float sliderEnd = rxB - 4.0f;
    if (sliderEnd > sliderStart + 24.0f) {
      float sw = sliderEnd - sliderStart;
      float tVal = ctx.book.totalPages > 1
                       ? std::min(1.0f, static_cast<float>(std::max(0, displayedEndPage - 1)) /
                                            static_cast<float>(ctx.book.totalPages - 1))
                       : 0.0f;
      nvgBeginPath(vg);
      nvgRoundedRect(vg, sliderStart, cyB - 3.0f, sw, 6.0f, 3.0f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 38));
      nvgFill(vg);

      nvgBeginPath(vg);
      nvgRoundedRect(vg, sliderStart, cyB - 3.0f, std::max(6.0f, sw * tVal), 6.0f, 3.0f);
      nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
      nvgFill(vg);

      nvgBeginPath(vg);
      nvgCircle(vg, sliderStart + sw * tVal, cyB, 5.5f);
      nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
      nvgFill(vg);
    }

    nvgRestore(vg);
  }

  // READER TELEMETRY OSD (top-left, smoothly glides up with top bar when HUD hides)
  if (ctx.settings.showReaderStats) {
    std::string statsText;
    if (ctx.sysStats.hasCpu) {
      statsText += "CPU " + std::to_string(ctx.sysStats.cpuPct) + "%";
    }
    if (ctx.sysStats.hasMem) {
      if (!statsText.empty()) statsText += " · ";
      statsText += "RAM " + std::to_string(ctx.sysStats.ramUsedMb) + "M";
    }
    if (ctx.sysStats.hasTemp) {
      if (!statsText.empty()) statsText += " · ";
      statsText += std::to_string(ctx.sysStats.tempC) + "°C";
    }
    if (!statsText.empty()) statsText += " · ";
    statsText += std::to_string(ctx.sysStats.uiFps) + "fps/" +
                 std::to_string(ctx.sysStats.screenHz) + "Hz";

    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 9.5f);
    float sb[4];
    nvgTextBounds(vg, 0, 0, statsText.c_str(), nullptr, sb);
    float sw = std::min(virtualW - 24.0f, (sb[2] - sb[0]) + 16.0f);
    float sh = 20.0f;
    float sx = 12.0f;
    float sy = hudSlide_ * 40.0f + 8.0f;
    Gfx::drawFlushRect(vg, sx, sy, sw, sh, 6.0f,
                       gfx.ui(2, 6, 23, 136), gfx.ui(255, 255, 255, 24), 1.0f, true);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 215));
    nvgText(vg, sx + 8.0f, sy + sh * 0.5f, statsText.c_str(), nullptr);
  }

  // QUICK SETTINGS DRAWER ([Start])
  if (ctx.quickMenuOpen) {
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, virtualW, virtualH);
    nvgFillColor(vg, gfx.ui(0, 0, 0, 148));
    nvgFill(vg);

    float mw = std::min(440.0f, virtualW - 24.0f);
    float mh = 336.0f;
    float mx = (virtualW - mw) * 0.5f;
    float my = (virtualH - mh) * 0.5f;
    Gfx::drawFlushRect(vg, mx, my, mw, mh, 12.0f,
                       gfx.ui(16, 20, 29, 245), gfx.ui(255, 255, 255, 38), 1.0f, true);

    // Header
    drawIcon(vg, IconId::SlidersHorizontal, mx + 14.0f, my + 12.0f, 16.0f, gfx.ui(252, 211, 77, 255));
    nvgFontFace(vg, "sans-semi");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, mx + 38.0f, my + 20.0f, "Tùy chỉnh Nhanh", nullptr);

    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 9.5f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, mx + mw - 14.0f, my + 20.0f, "[▲▼] Chọn · [◀▶] Đổi · [B] Đóng", nullptr);

    nvgBeginPath(vg);
    nvgMoveTo(vg, mx + 14.0f, my + 38.0f);
    nvgLineTo(vg, mx + mw - 14.0f, my + 38.0f);
    nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    float ry = my + 48.0f;
    float rw = mw - 28.0f;
    float rh = 26.0f;
    float rgap = 5.0f;

    auto drawRowBg = [&](int rIdx) {
      bool sel = (ctx.quickMenuIndex == rIdx);
      Gfx::drawFlushRect(vg, mx + 14.0f, ry, rw, rh, 8.0f,
                         sel ? gfx.ui(14, 165, 233, 46) : gfx.ui(255, 255, 255, 10),
                         sel ? gfx.ui(56, 189, 248, 128) : nvgRGBA(0, 0, 0, 0),
                         sel ? 1.0f : 0.0f, true);
    };

    // Row 0: Màu nền
    drawRowBg(0);
    drawIcon(vg, IconId::Palette, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(253, 164, 175, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Màu nền", nullptr);

    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
    nvgText(vg, mx + 14.0f + rw - 10.0f, ry + 13.0f, theme.name, nullptr);
    float swatchX = mx + 14.0f + rw - 74.0f - 5 * 22.0f;
    for (int i = 0; i < 5; ++i) {
      const ThemePalette& tp = getThemePalette(static_cast<ReaderTheme>(i));
      bool active = (static_cast<int>(ctx.settings.readerTheme) == i);
      float sx = swatchX + i * 22.0f + 8.0f;
      float sy = ry + 13.0f;
      if (active) {
        nvgBeginPath(vg);
        nvgCircle(vg, sx, sy, 10.0f);
        nvgFillColor(vg, gfx.ui(56, 189, 248, 102));
        nvgFill(vg);
      }
      nvgBeginPath(vg);
      nvgCircle(vg, sx, sy, active ? 8.0f : 7.0f);
      nvgFillColor(vg, Gfx::toNvg(tp.pageBg));
      nvgFill(vg);
      nvgStrokeColor(vg, active ? gfx.ui(56, 189, 248, 255) : gfx.ui(255, 255, 255, 64));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
    }
    ry += rh + rgap;

    // Row 1: Lật trang
    drawRowBg(1);
    drawIcon(vg, IconId::BookCopy, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(110, 231, 183, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Lật trang", nullptr);
    {
      float px = mx + 14.0f + rw - 10.0f;
      nvgFontSize(vg, 10.0f);
      for (int i = 3; i >= 0; --i) {
        PageTurnMode pm = static_cast<PageTurnMode>(i);
        const char* lbl = pageTurnLabel(pm);
        bool act = (ctx.settings.pageTurnMode == pm);
        nvgFontFace(vg, act ? "sans-semi" : "sans-medium");
        float lb[4];
        nvgTextBounds(vg, 0, 0, lbl, nullptr, lb);
        float bw = (lb[2] - lb[0]) + 12.0f;
        px -= bw;
        Gfx::drawFlushRect(vg, px, ry + 4.0f, bw, 18.0f, 4.0f,
                           act ? gfx.ui(14, 165, 233, 255) : gfx.ui(255, 255, 255, 20),
                           nvgRGBA(0, 0, 0, 0), 0.0f);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, act ? gfx.ui(2, 6, 23, 255) : gfx.ui(203, 213, 225, 255));
        nvgText(vg, px + bw * 0.5f, ry + 13.0f, lbl, nullptr);
        px -= 4.0f;
      }
    }
    ry += rh + rgap;

    // Row 2: Cỡ chữ
    drawRowBg(2);
    drawIcon(vg, IconId::Type, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(165, 180, 252, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Cỡ chữ", nullptr);
    {
      float rRight = mx + 14.0f + rw - 10.0f;
      Gfx::drawFlushRect(vg, rRight - 28.0f, ry + 4.0f, 28.0f, 18.0f, 4.0f,
                         gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
      nvgText(vg, rRight - 14.0f, ry + 13.0f, "A+", nullptr);

      char fsStr[16];
      std::snprintf(fsStr, sizeof(fsStr), "%d", ctx.settings.fontSize);
      nvgFontFace(vg, "mono");
      nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
      nvgText(vg, rRight - 50.0f, ry + 13.0f, fsStr, nullptr);

      Gfx::drawFlushRect(vg, rRight - 98.0f, ry + 4.0f, 28.0f, 18.0f, 4.0f,
                         gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
      nvgFontFace(vg, "sans-medium");
      nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
      nvgText(vg, rRight - 84.0f, ry + 13.0f, "A-", nullptr);
    }
    ry += rh + rgap;

    // Row 3: Độ sáng
    drawRowBg(3);
    drawIcon(vg, IconId::Sun, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(125, 211, 252, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Độ sáng", nullptr);
    {
      int br = std::clamp(ctx.settings.brightness, 20, 100);
      float tBr = static_cast<float>(br - 20) / 80.0f;
      float rRight = mx + 14.0f + rw - 10.0f;
      char brStr[16];
      std::snprintf(brStr, sizeof(brStr), "%d%%", br);
      nvgFontFace(vg, "mono");
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
      nvgText(vg, rRight, ry + 13.0f, brStr, nullptr);

      float barX = rRight - 40.0f - 96.0f;
      nvgBeginPath(vg);
      nvgRoundedRect(vg, barX, ry + 10.5f, 96.0f, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 38));
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgRoundedRect(vg, barX, ry + 10.5f, 96.0f * tBr, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgCircle(vg, barX + 96.0f * tBr, ry + 13.0f, 5.0f);
      nvgFill(vg);
    }
    ry += rh + rgap;

    // Row 4: Ánh sáng ấm
    drawRowBg(4);
    drawIcon(vg, IconId::Sunset, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(252, 211, 77, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Ánh sáng ấm", nullptr);
    {
      int wm = std::clamp(ctx.settings.warmth, 0, 65);
      float tWm = static_cast<float>(wm) / 65.0f;
      float rRight = mx + 14.0f + rw - 10.0f;
      char wmStr[16];
      std::snprintf(wmStr, sizeof(wmStr), "%d%%", wm);
      nvgFontFace(vg, "mono");
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(252, 211, 77, 255));
      nvgText(vg, rRight, ry + 13.0f, wmStr, nullptr);

      float barX = rRight - 40.0f - 96.0f;
      nvgBeginPath(vg);
      nvgRoundedRect(vg, barX, ry + 10.5f, 96.0f, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 38));
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgRoundedRect(vg, barX, ry + 10.5f, 96.0f * tWm, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(251, 191, 36, 255));
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgCircle(vg, barX + 96.0f * tWm, ry + 13.0f, 5.0f);
      nvgFill(vg);
    }
    ry += rh + rgap;

    // Row 5: Bố cục
    drawRowBg(5);
    drawIcon(vg, IconId::Columns2, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(110, 231, 183, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Bố cục", nullptr);
    {
      float rRight = mx + 14.0f + rw - 10.0f;
      char rotLabel[24];
      std::snprintf(rotLabel, sizeof(rotLabel), "Xoay %d°", ctx.settings.rotation);
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 10.0f);
      float rb[4];
      nvgTextBounds(vg, 0, 0, rotLabel, nullptr, rb);
      float bwRot = (rb[2] - rb[0]) + 32.0f;
      float rxRot = rRight - bwRot;
      Gfx::drawFlushRect(vg, rxRot, ry + 4.0f, bwRot, 18.0f, 4.0f,
                         gfx.ui(245, 158, 11, 51), gfx.ui(251, 191, 36, 102), 1.0f, true);
      drawIcon(vg, IconId::RotateCw, rxRot + 8.0f, ry + 7.0f, 12.0f, gfx.ui(253, 230, 138, 255));
      nvgFillColor(vg, gfx.ui(253, 230, 138, 255));
      nvgText(vg, rxRot + 24.0f, ry + 13.0f, rotLabel, nullptr);

      const char* pgLbl = ctx.settings.twoPageSpread ? "2 Trang" : "1 Trang";
      nvgTextBounds(vg, 0, 0, pgLbl, nullptr, rb);
      float bwPg = (rb[2] - rb[0]) + 32.0f;
      float rxPg = rxRot - 6.0f - bwPg;
      bool tw = ctx.settings.twoPageSpread;
      Gfx::drawFlushRect(vg, rxPg, ry + 4.0f, bwPg, 18.0f, 4.0f,
                         tw ? gfx.ui(16, 185, 129, 64) : gfx.ui(255, 255, 255, 20),
                         tw ? gfx.ui(52, 211, 153, 102) : nvgRGBA(0, 0, 0, 0),
                         tw ? 1.0f : 0.0f, true);
      drawIcon(vg, IconId::BookOpen, rxPg + 8.0f, ry + 7.0f, 12.0f,
               tw ? gfx.ui(167, 243, 208, 255) : gfx.ui(203, 213, 225, 255));
      nvgFillColor(vg, tw ? gfx.ui(167, 243, 208, 255) : gfx.ui(203, 213, 225, 255));
      nvgText(vg, rxPg + 24.0f, ry + 13.0f, pgLbl, nullptr);
    }
    ry += rh + rgap;

    // Row 6: Nền PDF/CBZ (Theo màu nền / Theo mép trang)
    drawRowBg(6);
    drawIcon(vg, IconId::FileText, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(196, 181, 253, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Nền PDF/CBZ", nullptr);
    {
      bool edgeOn = ctx.settings.imageBgEdgeMatch;
      const char* modeLbl = edgeOn ? "Theo mép trang" : "Theo màu nền";
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 10.0f);
      float mb[4];
      nvgTextBounds(vg, 0, 0, modeLbl, nullptr, mb);
      float bw = (mb[2] - mb[0]) + 18.0f;
      float bx = mx + 14.0f + rw - 10.0f - bw;
      Gfx::drawFlushRect(vg, bx, ry + 4.0f, bw, 18.0f, 4.0f,
                         edgeOn ? gfx.ui(14, 165, 233, 64) : gfx.ui(255, 255, 255, 20),
                         edgeOn ? gfx.ui(56, 189, 248, 120) : gfx.ui(255, 255, 255, 36),
                         1.0f, true);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, edgeOn ? gfx.ui(186, 230, 253, 255) : gfx.ui(203, 213, 225, 255));
      nvgText(vg, bx + bw * 0.5f, ry + 13.0f, modeLbl, nullptr);
    }
    ry += rh + rgap;

    // Row 7: Cắt viền thông minh (chỉ khả dụng cho PDF / CBZ; mờ & khóa với EPUB / TXT)
    {
      bool canCrop = isSmartCropAllowed(ctx.book);
      if (canCrop) {
        drawRowBg(7);
      } else {
        Gfx::drawFlushRect(vg, mx + 14.0f, ry, rw, rh, 8.0f,
                           gfx.ui(255, 255, 255, 5), nvgRGBA(0, 0, 0, 0), 0.0f, true);
      }
      drawIcon(vg, IconId::Crop, mx + 24.0f, ry + 6.0f, 14.0f,
               canCrop ? gfx.ui(103, 232, 249, 255) : gfx.ui(148, 163, 184, 82));
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, canCrop ? gfx.ui(226, 232, 240, 255) : gfx.ui(148, 163, 184, 96));
      nvgText(vg, mx + 44.0f, ry + 13.0f, "Cắt viền thông minh", nullptr);

      bool cropOn = canCrop && ctx.settings.smartAutoCrop;
      const char* cropLbl = !canCrop ? "Không hỗ trợ" : (cropOn ? "Bật" : "Tắt");
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 10.0f);
      float cb[4];
      nvgTextBounds(vg, 0, 0, cropLbl, nullptr, cb);
      float bw = canCrop ? std::max(54.0f, (cb[2] - cb[0]) + 18.0f) : ((cb[2] - cb[0]) + 16.0f);
      float bx = mx + 14.0f + rw - 10.0f - bw;
      Gfx::drawFlushRect(vg, bx, ry + 4.0f, bw, 18.0f, 4.0f,
                         !canCrop ? gfx.ui(255, 255, 255, 10)
                                  : (cropOn ? gfx.ui(14, 165, 233, 64) : gfx.ui(255, 255, 255, 20)),
                         !canCrop ? gfx.ui(255, 255, 255, 18)
                                  : (cropOn ? gfx.ui(56, 189, 248, 120) : gfx.ui(255, 255, 255, 36)),
                         1.0f, true);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, !canCrop ? gfx.ui(148, 163, 184, 96)
                                : (cropOn ? gfx.ui(186, 230, 253, 255) : gfx.ui(203, 213, 225, 255)));
      nvgText(vg, bx + bw * 0.5f, ry + 13.0f, cropLbl, nullptr);
    }
    ry += rh + rgap;

    // Row 8: Thông số máy (CPU / RAM / Temp / FPS)
    drawRowBg(8);
    drawIcon(vg, IconId::Activity, mx + 24.0f, ry + 6.0f, 14.0f, gfx.ui(125, 211, 252, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, mx + 44.0f, ry + 13.0f, "Thông số máy", nullptr);
    {
      bool stOn = ctx.settings.showReaderStats;
      float bw = 68.0f;
      float bx = mx + 14.0f + rw - 10.0f - bw;
      Gfx::drawFlushRect(vg, bx, ry + 4.0f, bw, 18.0f, 4.0f,
                         stOn ? gfx.ui(16, 185, 129, 64) : gfx.ui(255, 255, 255, 20),
                         stOn ? gfx.ui(52, 211, 153, 102) : nvgRGBA(0, 0, 0, 0),
                         stOn ? 1.0f : 0.0f, true);
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 10.0f);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, stOn ? gfx.ui(167, 243, 208, 255) : gfx.ui(203, 213, 225, 255));
      nvgText(vg, bx + bw * 0.5f, ry + 13.0f, stOn ? "Hiển thị" : "Ẩn", nullptr);
    }
  }

  // TABLE OF CONTENTS & BOOKMARKS MODAL ([Y])
  if (ctx.tocOpen) {
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, virtualW, virtualH);
    nvgFillColor(vg, gfx.ui(0, 0, 0, 158));
    nvgFill(vg);

    auto chaptersList = BookStore::getBookChapters(ctx.book);
    int curChapIdx = 0, totChaps = 1;
    std::string curChapTitle;
    BookStore::getCurrentChapterInfo(ctx.book, curChapIdx, totChaps, curChapTitle,
                                     ctx.settings.twoPageSpread);

    std::vector<int> sortedBms = ctx.book.bookmarks;
    std::sort(sortedBms.begin(), sortedBms.end());
    sortedBms.erase(std::unique(sortedBms.begin(), sortedBms.end()), sortedBms.end());

    float mw = std::min(448.0f, virtualW - 24.0f);
    float maxH = virtualH * 0.86f;
    float listMaxH = std::min(240.0f, maxH - 96.0f);
    bool showBmFooter = (ctx.tocTab == TocTab::Bookmarks && !sortedBms.empty());
    int itemCount = (ctx.tocTab == TocTab::Chapters) ? static_cast<int>(chaptersList.size())
                                                     : static_cast<int>(sortedBms.size());
    float itemH = (ctx.tocTab == TocTab::Chapters) ? 33.0f : 46.0f;
    float itemGap = 6.0f;
    float contentListH = itemCount == 0
                             ? 112.0f
                             : (itemCount * itemH + std::max(0, itemCount - 1) * itemGap);
    float listH = std::min(listMaxH, contentListH);
    float mh = 14.0f + 38.0f + listH + (showBmFooter ? 32.0f : 14.0f);
    float mx = (virtualW - mw) * 0.5f;
    float my = (virtualH - mh) * 0.5f;

    Gfx::drawFlushRect(vg, mx, my, mw, mh, 12.0f,
                       gfx.ui(16, 20, 29, 245), gfx.ui(255, 255, 255, 38), 1.0f, true);

    // Tab Header
    bool chTab = (ctx.tocTab == TocTab::Chapters);
    char chTabLbl[48], bmTabLbl[48];
    std::snprintf(chTabLbl, sizeof(chTabLbl), "Chương (%zu)", chaptersList.size());
    std::snprintf(bmTabLbl, sizeof(bmTabLbl), "Đánh dấu trang (%zu)", sortedBms.size());

    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    float cb[4], bb[4];
    nvgTextBounds(vg, 0, 0, chTabLbl, nullptr, cb);
    nvgTextBounds(vg, 0, 0, bmTabLbl, nullptr, bb);
    float cw = (cb[2] - cb[0]) + 34.0f;
    float bw = (bb[2] - bb[0]) + 34.0f;

    float tx = mx + 14.0f;
    float ty = my + 14.0f;
    Gfx::drawFlushRect(vg, tx, ty, cw, 28.0f, 8.0f,
                       chTab ? gfx.ui(16, 185, 129, 51) : nvgRGBA(0, 0, 0, 0),
                       chTab ? gfx.ui(52, 211, 153, 115) : nvgRGBA(0, 0, 0, 0),
                       chTab ? 1.0f : 0.0f, true);
    drawIcon(vg, IconId::List, tx + 10.0f, ty + 7.0f, 14.0f,
             chTab ? gfx.ui(167, 243, 208, 255) : gfx.ui(148, 163, 184, 255));
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, chTab ? gfx.ui(167, 243, 208, 255) : gfx.ui(148, 163, 184, 255));
    nvgText(vg, tx + 28.0f, ty + 14.0f, chTabLbl, nullptr);

    float bx2 = tx + cw + 6.0f;
    Gfx::drawFlushRect(vg, bx2, ty, bw, 28.0f, 8.0f,
                       !chTab ? gfx.ui(244, 63, 94, 51) : nvgRGBA(0, 0, 0, 0),
                       !chTab ? gfx.ui(251, 113, 133, 115) : nvgRGBA(0, 0, 0, 0),
                       !chTab ? 1.0f : 0.0f, true);
    drawIcon(vg, IconId::Bookmark, bx2 + 10.0f, ty + 7.0f, 14.0f,
             !chTab ? gfx.ui(254, 205, 211, 255) : gfx.ui(148, 163, 184, 255));
    nvgFillColor(vg, !chTab ? gfx.ui(254, 205, 211, 255) : gfx.ui(148, 163, 184, 255));
    nvgText(vg, bx2 + 28.0f, ty + 14.0f, bmTabLbl, nullptr);

    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 9.5f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, mx + mw - 14.0f, ty + 14.0f, "[◀▶] Tab · [A] Tới · [B] Đóng", nullptr);

    nvgBeginPath(vg);
    nvgMoveTo(vg, mx + 14.0f, ty + 36.0f);
    nvgLineTo(vg, mx + mw - 14.0f, ty + 36.0f);
    nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    // Scrollable list area
    float listX = mx + 14.0f;
    float listY = ty + 42.0f;
    float listW = mw - 28.0f - 10.0f; // pr-2.5

    float maxScroll = std::max(0.0f, contentListH - listH);
    if (itemCount > 0) {
      int selI = std::clamp(ctx.tocIndex, 0, itemCount - 1);
      float itemTop = selI * (itemH + itemGap);
      float itemBot = itemTop + itemH;
      if (itemTop < tocScrollY_) tocScrollY_ = itemTop;
      if (itemBot > tocScrollY_ + listH) tocScrollY_ = itemBot - listH;
      tocScrollY_ = std::clamp(tocScrollY_, 0.0f, maxScroll);
    } else {
      tocScrollY_ = 0.0f;
    }

    nvgSave(vg);
    nvgScissor(vg, listX, listY, listW, listH);

    if (chTab) {
      for (int i = 0; i < static_cast<int>(chaptersList.size()); ++i) {
        const auto& chap = chaptersList[i];
        float iy = listY + i * (itemH + itemGap) - tocScrollY_;
        if (iy + itemH < listY || iy > listY + listH) continue;
        bool selected = (i == ctx.tocIndex);
        bool isCur = (i == curChapIdx);

        NVGcolor rowFill = selected ? gfx.ui(14, 165, 233, 56)
                           : isCur  ? gfx.ui(16, 185, 129, 26)
                                    : gfx.ui(255, 255, 255, 10);
        NVGcolor rowRing = selected ? gfx.ui(56, 189, 248, 140)
                           : isCur  ? gfx.ui(52, 211, 153, 64)
                                    : nvgRGBA(0, 0, 0, 0);
        Gfx::drawFlushRect(vg, listX, iy, listW, itemH, 8.0f, rowFill, rowRing,
                           (selected || isCur) ? 1.0f : 0.0f, true);

        char pgNum[16];
        std::snprintf(pgNum, sizeof(pgNum), "%d", chap.pageIdx + 1);
        nvgFontFace(vg, "mono");
        nvgFontSize(vg, 10.5f);
        nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
        nvgText(vg, listX + listW - 10.0f, iy + itemH * 0.5f, pgNum, nullptr);

        nvgFontFace(vg, "sans-medium");
        nvgFontSize(vg, 11.0f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, selected ? gfx.ui(255, 255, 255, 255)
                         : isCur  ? gfx.ui(209, 250, 229, 255)
                                  : gfx.ui(203, 213, 225, 255));
        std::string cutT = Gfx::truncateEllipsis(vg, chap.title, listW - 60.0f);
        nvgText(vg, listX + 10.0f, iy + itemH * 0.5f, cutT.c_str(), nullptr);
        if (isCur) {
          float tb2[4];
          nvgTextBounds(vg, 0, 0, cutT.c_str(), nullptr, tb2);
          drawIcon(vg, IconId::Check, listX + 10.0f + (tb2[2] - tb2[0]) + 6.0f,
                   iy + itemH * 0.5f - 7.0f, 14.0f, gfx.ui(110, 231, 183, 255));
        }
      }
    } else if (sortedBms.empty()) {
      Gfx::drawFlushRect(vg, listX, listY, listW, listH, 8.0f,
                         gfx.ui(255, 255, 255, 10), nvgRGBA(0, 0, 0, 0), 0.0f);
      float cxE = listX + listW * 0.5f;
      drawIcon(vg, IconId::Bookmark, cxE - 12.0f, listY + 18.0f, 24.0f, gfx.ui(100, 116, 139, 255));
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 12.0f);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
      nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
      nvgText(vg, cxE, listY + 50.0f, "Chưa có đánh dấu trang nào", nullptr);
      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 10.5f);
      nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
      nvgText(vg, cxE, listY + 70.0f, "Khi đang đọc, bấm đồng thời [L2+R2] để đánh dấu trang hiện tại.", nullptr);
    } else {
      for (int i = 0; i < static_cast<int>(sortedBms.size()); ++i) {
        int pageIdx = sortedBms[i];
        float iy = listY + i * (itemH + itemGap) - tocScrollY_;
        if (iy + itemH < listY || iy > listY + listH) continue;
        bool selected = (i == ctx.tocIndex);

        Gfx::drawFlushRect(vg, listX, iy, listW, itemH, 8.0f,
                           selected ? gfx.ui(244, 63, 94, 51) : gfx.ui(255, 255, 255, 10),
                           selected ? gfx.ui(251, 113, 133, 140) : nvgRGBA(0, 0, 0, 0),
                           selected ? 1.0f : 0.0f, true);

        const BookPage* bp = (pageIdx >= 0 && pageIdx < totalP) ? &ctx.book.pages[pageIdx] : nullptr;
        std::string chap = bp ? bp->chapter : ("Trang " + std::to_string(pageIdx + 1));
        std::string snip;
        if (bp && !bp->heading.empty()) snip = bp->heading;
        else if (bp && !bp->paragraphs.empty()) snip = bp->paragraphs[0];
        else snip = "Trang " + std::to_string(pageIdx + 1) + "/" + std::to_string(ctx.book.totalPages);

        int pct = static_cast<int>(std::round((static_cast<float>(pageIdx + 1) /
                                               std::max(1, ctx.book.totalPages)) *
                                              100.0f));
        char rightTxt[32];
        std::snprintf(rightTxt, sizeof(rightTxt), "Tr.%d (%d%%)", pageIdx + 1, pct);

        drawIcon(vg, IconId::BookmarkFilled, listX + 10.0f, iy + 9.0f, 12.0f, gfx.ui(251, 113, 133, 255));
        nvgFontFace(vg, "sans-medium");
        nvgFontSize(vg, 11.0f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
        nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
        Gfx::drawTextTruncated(vg, listX + 26.0f, iy + 8.0f, listW - 125.0f, chap);

        nvgFontFace(vg, "sans");
        nvgFontSize(vg, 10.0f);
        nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
        Gfx::drawTextTruncated(vg, listX + 26.0f, iy + 25.0f, listW - 125.0f, snip);

        drawIcon(vg, IconId::Trash2, listX + listW - 22.0f, iy + 17.0f, 12.0f, gfx.ui(148, 163, 184, 255));
        nvgFontFace(vg, "mono");
        nvgFontSize(vg, 10.0f);
        nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
        nvgText(vg, listX + listW - 30.0f, iy + itemH * 0.5f, rightTxt, nullptr);
      }
    }
    nvgRestore(vg);

    // Thin translucent scrollbar indicator
    if (contentListH > listH + 2.0f) {
      float trackX = mx + mw - 14.0f - 2.5f;
      float trackY = listY + 4.0f;
      float trackH = listH - 8.0f;
      nvgBeginPath(vg);
      nvgRoundedRect(vg, trackX, trackY, 2.5f, trackH, 1.25f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 20));
      nvgFill(vg);

      float thumbRatio = std::max(0.16f, listH / contentListH);
      float thumbH = trackH * thumbRatio;
      float thumbY = trackY + (maxScroll > 0.0f ? (tocScrollY_ / maxScroll) * (trackH - thumbH) : 0.0f);
      nvgBeginPath(vg);
      nvgRoundedRect(vg, trackX, thumbY, 2.5f, thumbH, 1.25f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 89));
      nvgFill(vg);
    }

    if (showBmFooter) {
      nvgBeginPath(vg);
      nvgMoveTo(vg, mx + 14.0f, my + mh - 28.0f);
      nvgLineTo(vg, mx + mw - 14.0f, my + mh - 28.0f);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);

      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 9.5f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
      nvgText(vg, mx + mw - 14.0f, my + mh - 14.0f, "[X] Xóa đánh dấu đang chọn", nullptr);
    }
  }

  // OSD TOAST (top-12 centered in rotated virtual viewport)
  if (!ctx.toastText.empty()) {
    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 11.0f);
    float tb[4];
    nvgTextBounds(vg, 0, 0, ctx.toastText.c_str(), nullptr, tb);
    float tw = (tb[2] - tb[0]) + 28.0f;
    float th = 26.0f;
    float tx = (virtualW - tw) * 0.5f;
    float ty = 48.0f;
    Gfx::drawFlushRect(vg, tx, ty, tw, th, 8.0f,
                       gfx.ui(2, 6, 23, 178), gfx.ui(56, 189, 248, 89), 1.0f, true);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(224, 242, 254, 255));
    nvgText(vg, tx + tw * 0.5f, ty + th * 0.5f, ctx.toastText.c_str(), nullptr);
  }

  // IN-APP BRIGHTNESS DIMMING OVERLAY
  int brightness = std::clamp(ctx.settings.brightness, 20, 100);
  if (brightness < 100) {
    float dimAlpha = ((100 - brightness) / 100.0f) * 0.82f;
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, virtualW, virtualH);
    nvgFillColor(vg, nvgRGBA(0, 0, 0, static_cast<uint8_t>(std::round(dimAlpha * 255.0f))));
    nvgFill(vg);
  }

  // BLUE LIGHT / WARMTH MULTIPLY FILTER
  if (ctx.settings.warmth > 0) {
    float wAlpha = ctx.settings.warmth * 0.0042f;
    nvgSave(vg);
    nvgGlobalCompositeBlendFunc(vg, NVG_DST_COLOR, NVG_ONE_MINUS_SRC_ALPHA);
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, virtualW, virtualH);
    nvgFillColor(vg, nvgRGBA(255, 148, 38, static_cast<uint8_t>(std::round(wAlpha * 255.0f))));
    nvgFill(vg);
    nvgRestore(vg);
  }

  nvgRestore(vg);
  nvgEndFrame(vg);
}

} // namespace cozy
