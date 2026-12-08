#include "LibraryView.hpp"
#include "Icons.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cozy {

namespace {

// Exact 3D perspective tilted ring constants matching LibraryStage.tsx RING_PATHS
void buildProjectedRingEllipse(NVGcontext* vg,
                               float offsetX,
                               float offsetY,
                               float scaleFactor) {
  constexpr int N = 120;
  constexpr float cx = 350.0f;
  constexpr float cy = 62.0f;
  constexpr float Rx = 285.0f;
  constexpr float Rz = 160.0f;
  constexpr float D = 760.0f;
  constexpr float tiltY = 0.25f;

  nvgBeginPath(vg);
  for (int i = 0; i < N; ++i) {
    float theta = (static_cast<float>(i) / N) * NVG_PI * 2.0f;
    float z = Rz * scaleFactor * std::cos(theta);
    float persp = D / (D - z);
    float x = offsetX + cx + Rx * scaleFactor * std::sin(theta) * persp;
    float y = offsetY + cy + z * tiltY * persp;
    if (i == 0) nvgMoveTo(vg, x, y);
    else nvgLineTo(vg, x, y);
  }
  nvgClosePath(vg);
}

void drawBatteryBadge(const Gfx& gfx,
                      NVGcontext* vg,
                      float rightX,
                      float centerY,
                      const BatteryInfo& bat,
                      float timeSec) {
  int safeLevel = std::max(0, std::min(100, bat.level));
  NVGcolor col = gfx.ui(bat.charging
                            ? nvgRGBA(0x7d, 0xd3, 0xfc, 255) // sky-300
                            : safeLevel <= 15
                                ? nvgRGBA(0xfb, 0x71, 0x85, 255) // rose-400
                                : safeLevel <= 30
                                    ? nvgRGBA(0xfc, 0xd3, 0x4d, 255) // amber-300
                                    : nvgRGBA(0x6e, 0xe7, 0xb7, 255)); // emerald-300

  if (!bat.charging && safeLevel <= 15) {
    float pulse = 0.55f + 0.45f * std::sin(timeSec * 5.0f);
    col.a *= pulse;
  }

  char buf[16];
  std::snprintf(buf, sizeof(buf), "%d%%", safeLevel);
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 11.0f);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, col);
  nvgText(vg, rightX, centerY, buf, nullptr);

  float bounds[4];
  nvgTextBounds(vg, 0, 0, buf, nullptr, bounds);
  float textW = bounds[2] - bounds[0];

  IconId icon = bat.charging
                  ? IconId::BatteryCharging
                  : safeLevel <= 15
                      ? IconId::BatteryWarning
                      : safeLevel <= 30
                          ? IconId::BatteryLow
                          : safeLevel <= 74
                              ? IconId::BatteryMedium
                              : IconId::BatteryFull;

  drawIcon(vg, icon, rightX - textW - 4.0f - 14.0f, centerY - 7.0f, 14.0f, col, 2.0f);
}

float measureFolderButtonW(NVGcontext* vg, const std::string& label) {
  nvgFontFace(vg, "sans-medium");
  nvgFontSize(vg, 10.5f);
  float b[4];
  nvgTextBounds(vg, 0, 0, label.c_str(), nullptr, b);
  return (b[2] - b[0]) + 20.0f; // px-2.5 = 10px each side
}

float smoothExpDecay(float cur, float target, float speed, float dt) {
  float f = 1.0f - std::exp(-speed * dt);
  return cur + (target - cur) * f;
}

constexpr int kMaxOrbitalVisible = 13;

SphereBookPose computeSphereTargetPose(int i, int count, int safeIdx, float sphereTilt) {
  float rel = static_cast<float>(i - safeIdx);
  while (rel > count * 0.5f) rel -= static_cast<float>(count);
  while (rel < -count * 0.5f) rel += static_cast<float>(count);

  int visibleSlots = std::min(count, kMaxOrbitalVisible);
  int halfSpan = (visibleSlots - 1) / 2;
  bool inWindow = (count <= kMaxOrbitalVisible) ||
                  (std::fabs(rel) <= static_cast<float>(halfSpan) + 0.01f);

  bool isCenter = (i == safeIdx);
  float lat = isCenter ? 0.0f : std::sin(i * 1.9f + sphereTilt * 0.5f) * 0.65f;
  constexpr float Rx = 236.0f;
  constexpr float Ry = 84.0f;

  if (!inWindow) {
    SphereBookPose p;
    p.x = 0.0f;
    p.y = std::sin(lat) * Ry;
    p.scale = 0.36f;
    p.opacity = 0.0f;
    p.zOrder = 0.0f;
    p.centerBlend = 0.0f;
    p.reflOpacity = 0.0f;
    return p;
  }

  float theta = (rel / static_cast<float>(std::max(1, visibleSlots))) * NVG_PI * 2.0f;
  float orbX = std::sin(theta) * std::cos(lat) * Rx;
  float orbY = std::sin(lat) * Ry;
  float orbZ = isCenter ? 1.0f : (std::cos(theta) * std::cos(lat));
  float depthNorm = (orbZ + 1.0f) * 0.5f;

  SphereBookPose p;
  p.x = isCenter ? 0.0f : orbX;
  p.y = isCenter ? -6.0f : orbY;
  p.scale = isCenter ? 1.06f : (0.45f + depthNorm * 0.42f);
  p.opacity = isCenter ? 1.0f : (0.34f + depthNorm * 0.62f);
  p.zOrder = isCenter ? 60.0f : std::round(depthNorm * 45.0f);
  p.centerBlend = isCenter ? 1.0f : 0.0f;
  p.reflOpacity = isCenter ? 0.92f : (depthNorm > 0.65f ? 0.55f : 0.0f);
  return p;
}

} // namespace

void LibraryView::update(float dt, const LibraryRenderContext& ctx) {
  int count = static_cast<int>(ctx.filteredBooks.size());
  int safeIdx = count > 0 ? std::clamp(ctx.selectedIndex, 0, count - 1) : 0;

  // Shortest circular wrap for ring & cascade modes when looping 0 <-> count-1
  if (count > 2 && (ctx.viewMode == LibraryViewMode::Ring ||
                    ctx.viewMode == LibraryViewMode::Cascade)) {
    float diff = static_cast<float>(safeIdx) - anim_.animSelectedIdx;
    if (diff > count * 0.5f) anim_.animSelectedIdx += count;
    else if (diff < -count * 0.5f) anim_.animSelectedIdx -= count;
  }

  anim_.animSelectedIdx = smoothExpDecay(anim_.animSelectedIdx, static_cast<float>(safeIdx), 15.0f, dt);
  if (count > 0) {
    while (anim_.animSelectedIdx >= count) anim_.animSelectedIdx -= count;
    while (anim_.animSelectedIdx < 0) anim_.animSelectedIdx += count;
    float selDiff = static_cast<float>(safeIdx) - anim_.animSelectedIdx;
    if (count > 2 && (ctx.viewMode == LibraryViewMode::Ring || ctx.viewMode == LibraryViewMode::Cascade)) {
      if (selDiff > count * 0.5f) selDiff -= count;
      else if (selDiff < -count * 0.5f) selDiff += count;
    }
    if (std::fabs(selDiff) < 0.002f) anim_.animSelectedIdx = static_cast<float>(safeIdx);
  } else {
    anim_.animSelectedIdx = 0.0f;
  }

  anim_.animSphereTilt = smoothExpDecay(anim_.animSphereTilt, ctx.sphereTilt, 14.0f, dt);
  if (std::fabs(anim_.animSphereTilt - ctx.sphereTilt) < 0.002f) {
    anim_.animSphereTilt = ctx.sphereTilt;
  }

  // View enter transition trigger
  std::string vk = std::to_string(static_cast<int>(ctx.viewMode)) + "-" + ctx.activeFolder;
  bool viewChanged = (vk != anim_.lastViewKey);
  if (viewChanged) {
    anim_.lastViewKey = vk;
    anim_.viewEnterElapsed = 0.0f;
    anim_.animSelectedIdx = static_cast<float>(safeIdx);
    anim_.spherePosesValid = false;
    anim_.sphereAnimElapsed = 1.0f;
    anim_.sphereLastIdx = safeIdx;
    anim_.sphereFromPoses.clear();
    anim_.sphereCurPoses.clear();
  } else {
    anim_.viewEnterElapsed = std::min(1.0f, anim_.viewEnterElapsed + dt / 0.48f);
  }

  // Bookshelf / Grid smooth scroll target tracking
  bool scrollMoving = false;
  if (count > 0 && (ctx.viewMode == LibraryViewMode::Bookshelf || ctx.viewMode == LibraryViewMode::Grid)) {
    float footerH = ctx.settings.showHints ? 32.0f : 0.0f;
    float mainBottom = LOGICAL_H - footerH - 29.0f;
    float mainH = std::max(80.0f, mainBottom - 76.0f);
    int totalRows = (count + 4) / 5;
    int curRow = safeIdx / 5;
    float targetScroll = 0.0f;
    if (ctx.viewMode == LibraryViewMode::Bookshelf) {
      constexpr float rowSpacing = 128.0f + 4.0f + 12.0f + 16.0f;
      float contentH = 20.0f + totalRows * rowSpacing + 8.0f;
      float maxScroll = std::max(0.0f, contentH - mainH);
      if (curRow == 0) targetScroll = 0.0f;
      else if (curRow >= totalRows - 1) targetScroll = maxScroll;
      else {
        float rowCenter = 20.0f + curRow * rowSpacing + 64.0f;
        targetScroll = std::clamp(rowCenter - mainH * 0.5f, 0.0f, maxScroll);
      }
    } else {
      constexpr float cellH = 157.33f + 6.0f + 51.0f;
      constexpr float rowStep = cellH + 14.0f;
      float contentH = 16.0f + totalRows * rowStep + 10.0f;
      float maxScroll = std::max(0.0f, contentH - mainH);
      if (curRow == 0) targetScroll = 0.0f;
      else if (curRow >= totalRows - 1) targetScroll = maxScroll;
      else {
        float rowCenter = 16.0f + curRow * rowStep + cellH * 0.5f;
        targetScroll = std::clamp(rowCenter - mainH * 0.5f, 0.0f, maxScroll);
      }
    }
    if (viewChanged) {
      anim_.animScrollY = targetScroll;
    } else {
      anim_.animScrollY = smoothExpDecay(anim_.animScrollY, targetScroll, 15.0f, dt);
      if (std::fabs(targetScroll - anim_.animScrollY) < 0.2f) {
        anim_.animScrollY = targetScroll;
      } else {
        scrollMoving = true;
      }
    }
  }

  // Sphere mode simultaneous per-book ease-out interpolation (350ms, matches web transition-all)
  if (ctx.viewMode == LibraryViewMode::Sphere && count > 0) {
    if (!anim_.spherePosesValid) {
      anim_.sphereCurPoses.clear();
      for (int i = 0; i < count; ++i) {
        anim_.sphereCurPoses[ctx.filteredBooks[i].id] =
            computeSphereTargetPose(i, count, safeIdx, anim_.animSphereTilt);
      }
      anim_.sphereFromPoses = anim_.sphereCurPoses;
      anim_.sphereLastIdx = safeIdx;
      anim_.sphereAnimElapsed = 1.0f;
      anim_.spherePosesValid = true;
    } else if (safeIdx != anim_.sphereLastIdx) {
      anim_.sphereFromPoses = anim_.sphereCurPoses;
      anim_.sphereLastIdx = safeIdx;
      anim_.sphereAnimElapsed = 0.0f;
    }

    if (anim_.sphereAnimElapsed < 1.0f) {
      anim_.sphereAnimElapsed = std::min(1.0f, anim_.sphereAnimElapsed + dt / 0.35f);
    }
    float ep = (anim_.sphereAnimElapsed >= 1.0f)
                   ? 1.0f
                   : Gfx::cubicBezier(anim_.sphereAnimElapsed, 0.0f, 0.0f, 0.58f, 1.0f);

    std::unordered_map<std::string, SphereBookPose> nextCur;
    nextCur.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
      const std::string& bid = ctx.filteredBooks[i].id;
      SphereBookPose tgt = computeSphereTargetPose(i, count, safeIdx, anim_.animSphereTilt);
      auto itFrom = anim_.sphereFromPoses.find(bid);
      SphereBookPose from = (itFrom != anim_.sphereFromPoses.end()) ? itFrom->second : tgt;
      SphereBookPose cur;
      cur.x = from.x + (tgt.x - from.x) * ep;
      cur.y = from.y + (tgt.y - from.y) * ep;
      cur.scale = from.scale + (tgt.scale - from.scale) * ep;
      cur.opacity = from.opacity + (tgt.opacity - from.opacity) * ep;
      cur.zOrder = from.zOrder + (tgt.zOrder - from.zOrder) * ep;
      cur.centerBlend = from.centerBlend + (tgt.centerBlend - from.centerBlend) * ep;
      cur.reflOpacity = from.reflOpacity + (tgt.reflOpacity - from.reflOpacity) * ep;
      nextCur.emplace(bid, cur);
    }
    anim_.sphereCurPoses.swap(nextCur);
  }

  // Folder ribbon animation trigger
  int totalF = static_cast<int>(ctx.folderTabs.size());
  int activeF = 0;
  for (int i = 0; i < totalF; ++i) {
    if (ctx.folderTabs[i].id == ctx.activeFolder) {
      activeF = i;
      break;
    }
  }

  if (anim_.prevFolderCount == ctx.folderTabs.size() && totalF > 1 && anim_.prevFolderIdx != activeF) {
    int stepDelta = activeF - anim_.prevFolderIdx;
    if (stepDelta > totalF / 2) stepDelta -= totalF;
    if (stepDelta < -totalF / 2) stepDelta += totalF;

    float curOffset = 0.0f;
    if (anim_.folderSlideElapsed < 1.0f) {
      float p = Gfx::cubicBezier(anim_.folderSlideElapsed, 0.22f, 1.0f, 0.36f, 1.0f);
      curOffset = anim_.folderSlideStartPx * (1.0f - p);
    }
    // Estimate ~72px average step width; exact layout will also be smooth
    float stepPx = (stepDelta > 0 ? 1.0f : -1.0f) * std::abs(stepDelta) * 76.0f;
    anim_.folderSlideStartPx = stepPx + curOffset;
    anim_.folderSlideElapsed = 0.0f;
  }
  anim_.prevFolderIdx = activeF;
  anim_.prevFolderCount = ctx.folderTabs.size();
  if (anim_.folderSlideElapsed < 1.0f) {
    anim_.folderSlideElapsed = std::min(1.0f, anim_.folderSlideElapsed + dt / 0.38f);
  }

  // View switcher pill expansion (500ms)
  int activeViewInt = static_cast<int>(ctx.viewMode);
  bool modeMoving = false;
  for (int i = 0; i < 8; ++i) {
    float target = (i == activeViewInt) ? 1.0f : 0.0f;
    anim_.modeExpand[i] = smoothExpDecay(anim_.modeExpand[i], target, 10.5f, dt);
    if (std::fabs(anim_.modeExpand[i] - target) < 0.003f) {
      anim_.modeExpand[i] = target;
    } else {
      modeMoving = true;
    }
  }

  // Ambient wash color interpolation (700ms)
  bool ambMoving = false;
  if (count > 0) {
    const BookItem& ab = ctx.filteredBooks[safeIdx];
    const ColorRGBA& targetAmb =
        (ctx.settings.libraryCoverAmbient && ab.hasThumbAmbient)
            ? ab.thumbAmbientColor
            : ab.ambientColor;
    anim_.ambR = smoothExpDecay(anim_.ambR, static_cast<float>(targetAmb.r), 5.0f, dt);
    anim_.ambG = smoothExpDecay(anim_.ambG, static_cast<float>(targetAmb.g), 5.0f, dt);
    anim_.ambB = smoothExpDecay(anim_.ambB, static_cast<float>(targetAmb.b), 5.0f, dt);
    anim_.ambA = smoothExpDecay(anim_.ambA, static_cast<float>(targetAmb.a), 5.0f, dt);
    if (std::fabs(anim_.ambR - targetAmb.r) < 0.4f) anim_.ambR = static_cast<float>(targetAmb.r);
    else ambMoving = true;
    if (std::fabs(anim_.ambG - targetAmb.g) < 0.4f) anim_.ambG = static_cast<float>(targetAmb.g);
    else ambMoving = true;
    if (std::fabs(anim_.ambB - targetAmb.b) < 0.4f) anim_.ambB = static_cast<float>(targetAmb.b);
    else ambMoving = true;
    if (std::fabs(anim_.ambA - targetAmb.a) < 0.4f) anim_.ambA = static_cast<float>(targetAmb.a);
    else ambMoving = true;
  }

  bool selMoving = (count > 0) && (std::fabs(anim_.animSelectedIdx - static_cast<float>(safeIdx)) > 0.002f);
  bool tiltMoving = std::fabs(anim_.animSphereTilt - ctx.sphereTilt) > 0.002f;
  isActiveAnim_ = selMoving || tiltMoving || scrollMoving || modeMoving || ambMoving ||
                  (anim_.viewEnterElapsed < 1.0f) ||
                  (anim_.folderSlideElapsed < 1.0f) ||
                  (ctx.viewMode == LibraryViewMode::Sphere && anim_.sphereAnimElapsed < 1.0f);
}

void LibraryView::render(Gfx& gfx, const LibraryRenderContext& ctx) {
  NVGcontext* vg = gfx.vg();
  int count = static_cast<int>(ctx.filteredBooks.size());
  int safeIdx = count > 0 ? std::clamp(ctx.selectedIndex, 0, count - 1) : 0;
  const BookItem* activeBook = count > 0 ? &ctx.filteredBooks[safeIdx] : nullptr;
  bool isBookshelf = (ctx.viewMode == LibraryViewMode::Bookshelf);

  // Vertical layout regions
  constexpr float TOP_H = 40.0f;
  constexpr float SWITCHER_H = 36.0f;
  constexpr float MAIN_Y = TOP_H + SWITCHER_H; // 76.0f
  float footerH = ctx.settings.showHints ? 32.0f : 0.0f;
  float captionH = activeBook ? 29.0f : 0.0f;
  float mainBottom = LOGICAL_H - footerH - captionH;
  float mainH = std::max(80.0f, mainBottom - MAIN_Y);
  float mainMidY = MAIN_Y + mainH * 0.5f;

  // View enter transform
  float veP = Gfx::cubicBezier(anim_.viewEnterElapsed, 0.22f, 1.0f, 0.36f, 1.0f);
  float stageAlpha = veP;
  float stageScale = 0.94f + 0.06f * veP;
  float stageTy = 8.0f * (1.0f - veP);

  // =========================================================================
  // PHASE 1: Background, Ambient Wash, Floor Plane & 3D SVG Tracks
  // =========================================================================
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  // 1a. Library Background
  if (isBookshelf) {
    NVGpaint bg = nvgLinearGradient(vg, 0, 0, 0, LOGICAL_H,
                                    gfx.ui(0x16, 0x13, 0x11, 255),
                                    gfx.ui(0x12, 0x0e, 0x0c, 255));
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
    nvgFillPaint(vg, bg);
    nvgFill(vg);
  } else {
    NVGpaint bg = nvgRadialGradient(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.35f,
                                    20.0f, LOGICAL_W * 0.68f,
                                    gfx.ui(0x12, 0x1e, 0x36, 255),
                                    gfx.ui(0x04, 0x06, 0x0b, 255));
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
    nvgFillPaint(vg, bg);
    nvgFill(vg);
  }

  // 1b. Dynamic Ambient Color Wash
  if (activeBook) {
    NVGcolor ambCol = gfx.ui(static_cast<uint8_t>(anim_.ambR),
                             static_cast<uint8_t>(anim_.ambG),
                             static_cast<uint8_t>(anim_.ambB),
                             static_cast<uint8_t>(anim_.ambA));
    NVGpaint wash = nvgRadialGradient(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.45f,
                                      0.0f, LOGICAL_W * 0.42f,
                                      ambCol, nvgRGBA(0, 0, 0, 0));
    nvgBeginPath(vg);
    nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
    nvgFillPaint(vg, wash);
    nvgFill(vg);
  }

  // 1c. Stage Floor & Mode Backdrop SVG Tracks
  nvgSave(vg);
  nvgScissor(vg, 0, MAIN_Y, LOGICAL_W, mainH);

  if (count > 0) {
    nvgGlobalAlpha(vg, stageAlpha);
    if (ctx.viewMode == LibraryViewMode::CoverFlow) {
      float floorTop = mainBottom - mainH * 0.40f;
      NVGpaint fg = nvgLinearGradient(vg, 0, floorTop, 0, mainBottom,
                                      gfx.ui(8, 47, 73, 64), gfx.ui(0, 0, 0, 242));
      nvgBeginPath(vg);
      nvgRect(vg, 0, floorTop, LOGICAL_W, mainBottom - floorTop);
      nvgFillPaint(vg, fg);
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, floorTop);
      nvgLineTo(vg, LOGICAL_W, floorTop);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 30));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
    } else if (ctx.viewMode == LibraryViewMode::Ring) {
      float floorTop = mainBottom - mainH * 0.40f;
      NVGpaint fg = nvgLinearGradient(vg, 0, floorTop, 0, mainBottom,
                                      gfx.ui(8, 47, 73, 51), gfx.ui(0, 0, 0, 255));
      nvgBeginPath(vg);
      nvgRect(vg, 0, floorTop, LOGICAL_W, mainBottom - floorTop);
      nvgFillPaint(vg, fg);
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, floorTop);
      nvgLineTo(vg, LOGICAL_W, floorTop);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);

      // Ring SVG 700x140 centered at (406, mainMidY - 22 + 56) -> offset (56, mainMidY - 22 + 56 - 62)
      float svgOx = LOGICAL_W * 0.5f - 350.0f;
      float svgOy = mainMidY - 22.0f + 56.0f - 62.0f;
      // Floor glow ellipse
      nvgSave(vg);
      nvgTranslate(vg, svgOx + 350.0f, svgOy + 64.0f);
      nvgScale(vg, 1.0f, 44.0f / 280.0f);
      NVGpaint rg = nvgRadialGradient(vg, 0, 0, 0, 280.0f,
                                      gfx.ui(56, 189, 248, 30), gfx.ui(56, 189, 248, 0));
      nvgBeginPath(vg);
      nvgCircle(vg, 0, 0, 280.0f);
      nvgFillPaint(vg, rg);
      nvgFill(vg);
      nvgRestore(vg);

      // Inner projected ellipse
      buildProjectedRingEllipse(vg, svgOx, svgOy, 0.86f);
      NVGpaint innerGrad = nvgLinearGradient(vg, 0, svgOy, 0, svgOy + 124.0f,
                                             gfx.ui(56, 189, 248, 16),
                                             gfx.ui(96, 165, 250, 72));
      nvgStrokePaint(vg, innerGrad);
      nvgStrokeWidth(vg, 0.85f);
      nvgStroke(vg);

      // Outer projected ellipse
      buildProjectedRingEllipse(vg, svgOx, svgOy, 1.0f);
      NVGpaint outerGrad = nvgLinearGradient(vg, 0, svgOy, 0, svgOy + 124.0f,
                                             gfx.ui(56, 189, 248, 42),
                                             gfx.ui(125, 211, 252, 199));
      nvgStrokePaint(vg, outerGrad);
      nvgStrokeWidth(vg, 1.25f);
      nvgStroke(vg);
    } else if (ctx.viewMode == LibraryViewMode::Cascade) {
      float floorTop = mainBottom - mainH * 0.40f;
      NVGpaint fg = nvgLinearGradient(vg, 0, floorTop, 0, mainBottom,
                                      gfx.ui(15, 23, 42, 64), gfx.ui(0, 0, 0, 255));
      nvgBeginPath(vg);
      nvgRect(vg, 0, floorTop, LOGICAL_W, mainBottom - floorTop);
      nvgFillPaint(vg, fg);
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, floorTop);
      nvgLineTo(vg, LOGICAL_W, floorTop);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 30));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
    } else if (ctx.viewMode == LibraryViewMode::Sphere) {
      float floorTop = mainBottom - mainH * 0.36f;
      NVGpaint fg = nvgLinearGradient(vg, 0, floorTop, 0, mainBottom,
                                      gfx.ui(8, 47, 73, 38), gfx.ui(0, 0, 0, 255));
      nvgBeginPath(vg);
      nvgRect(vg, 0, floorTop, LOGICAL_W, mainBottom - floorTop);
      nvgFillPaint(vg, fg);
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, floorTop);
      nvgLineTo(vg, LOGICAL_W, floorTop);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);

      // Orbital SVG ellipses centered in main
      float sc = 288.0f / 320.0f; // h-72 (288px) w-[540px]
      float cx = LOGICAL_W * 0.5f;
      float cy = mainMidY;
      auto drawOrb = [&](float rx, float ry, float rotDeg, NVGcolor col, float sw) {
        nvgSave(vg);
        nvgTranslate(vg, cx, cy);
        nvgScale(vg, sc, sc);
        nvgRotate(vg, rotDeg * NVG_PI / 180.0f);
        nvgBeginPath(vg);
        nvgEllipse(vg, 0, 0, rx, ry);
        nvgStrokeColor(vg, col);
        nvgStrokeWidth(vg, sw);
        nvgStroke(vg);
        nvgRestore(vg);
      };
      drawOrb(250, 96, 0, gfx.ui(56, 189, 248, 140), 1.0f);
      drawOrb(230, 72, -14, gfx.ui(96, 165, 250, 125), 0.9f);
      drawOrb(230, 72, 14, gfx.ui(56, 189, 248, 125), 0.9f);
    } else if (ctx.viewMode == LibraryViewMode::FanDeck) {
      float floorTop = mainBottom - mainH * 0.38f;
      NVGpaint fg = nvgLinearGradient(vg, 0, floorTop, 0, mainBottom,
                                      gfx.ui(15, 23, 42, 51), gfx.ui(0, 0, 0, 255));
      nvgBeginPath(vg);
      nvgRect(vg, 0, floorTop, LOGICAL_W, mainBottom - floorTop);
      nvgFillPaint(vg, fg);
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, floorTop);
      nvgLineTo(vg, LOGICAL_W, floorTop);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
    } else if (ctx.viewMode == LibraryViewMode::Spotlight) {
      float floorTop = mainMidY + 12.0f;
      NVGpaint fg = nvgLinearGradient(vg, 0, floorTop, 0, mainBottom,
                                      gfx.ui(15, 23, 42, 56), gfx.ui(0, 0, 0, 255));
      nvgBeginPath(vg);
      nvgRect(vg, 0, floorTop, LOGICAL_W, std::max(0.0f, mainBottom - floorTop));
      nvgFillPaint(vg, fg);
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgMoveTo(vg, 0, floorTop);
      nvgLineTo(vg, LOGICAL_W, floorTop);
      nvgStrokeColor(vg, gfx.ui(255, 255, 255, 30));
      nvgStrokeWidth(vg, 1.0f);
      nvgStroke(vg);
    }
  }

  nvgRestore(vg);
  nvgEndFrame(vg);

  // =========================================================================
  // PHASE 2: Hardware 3D Perspective Cards & Smooth Scroll (Bookshelf / Grid)
  // =========================================================================
  std::vector<CardDrawSpec> cards;
  struct RowShelfBg {
    float shelfY;
  };
  std::vector<RowShelfBg> shelfPlanks;
  struct GridCaptionSpec {
    const BookItem* book;
    float x, y, w;
    bool selected;
  };
  std::vector<GridCaptionSpec> gridCaptions;

  if (count > 0) {
    if (ctx.viewMode == LibraryViewMode::CoverFlow) {
      float cy = mainMidY - 24.0f + stageTy;
      for (int i = 0; i < count; ++i) {
        float offset = static_cast<float>(i) - anim_.animSelectedIdx;
        if (std::fabs(offset) > 4.6f) continue;
        float absO = std::fabs(offset);
        bool isCenter = (i == safeIdx);
        float blendCenter = std::max(0.0f, 1.0f - absO);
        float sign = offset < 0.0f ? -1.0f : (offset > 0.0f ? 1.0f : 0.0f);

        float tx = sign * (std::min(1.0f, absO) * 130.0f + std::max(0.0f, absO - 1.0f) * 74.0f);
        float tz = 70.0f * blendCenter + (-85.0f - absO * 35.0f) * (1.0f - blendCenter);
        float ry = (absO < 1.0f) ? (offset * -45.0f) : (sign * -45.0f);
        float sc = (1.06f * blendCenter + std::max(0.68f, 0.88f - absO * 0.08f) * (1.0f - blendCenter)) * stageScale;
        float op = (1.0f * blendCenter + std::max(0.38f, 0.88f - absO * 0.15f) * (1.0f - blendCenter)) * stageAlpha;

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = LOGICAL_W * 0.5f;
        spec.centerY = cy;
        spec.cardW = 132.0f;
        spec.cardH = 176.0f;
        spec.cornerRadius = 8.0f;
        spec.tx = tx;
        spec.tz = tz;
        spec.rotateYDeg = ry;
        spec.scale = sc;
        spec.opacity = op;
        spec.isSelected = isCenter;
        spec.ringWidth = isCenter ? 2.0f : 1.0f;
        spec.ringColor = isCenter ? ColorRGBA{0x38, 0xbd, 0xf8, 255}
                                  : ColorRGBA{255, 255, 255, 64};
        if (isCenter) {
          spec.glowRadius = 28.0f;
          spec.glowColor = {56, 189, 248, 128};
        } else {
          spec.glowRadius = 16.0f;
          spec.glowOffsetY = 8.0f;
          spec.glowColor = {0, 0, 0, 140};
        }
        spec.drawReflection = true;
        spec.reflectionOpacity = 0.90f;
        spec.zOrder = 30.0f - absO;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::Ring) {
      float cy = mainMidY - 22.0f + stageTy;
      int visibleSlots = std::min(count, kMaxOrbitalVisible);
      constexpr float maxRel = 6.5f;
      for (int i = 0; i < count; ++i) {
        float rel = static_cast<float>(i) - anim_.animSelectedIdx;
        while (rel > count * 0.5f) rel -= count;
        while (rel < -count * 0.5f) rel += count;

        float edgeFade = 1.0f;
        if (count > kMaxOrbitalVisible) {
          float absR = std::fabs(rel);
          if (absR > maxRel) continue;
          edgeFade = std::clamp((maxRel - absR) / 0.5f, 0.0f, 1.0f);
          if (edgeFade <= 0.005f) continue;
        }

        float angle = (rel / std::max(1, visibleSlots)) * NVG_PI * 2.0f;
        constexpr float Rx = 245.0f;
        constexpr float Rz = 140.0f;
        float x = std::sin(angle) * Rx;
        float z = std::cos(angle) * Rz;
        float depthNorm = (z + Rz) / (2.0f * Rz);
        bool isCenter = (i == safeIdx);
        float sc = (0.54f + depthNorm * 0.54f) * stageScale;
        float y = (1.0f - depthNorm) * -18.0f;
        float op = (0.36f + depthNorm * 0.64f) * stageAlpha * edgeFade;
        float ry = -std::sin(angle) * 32.0f;

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = LOGICAL_W * 0.5f;
        spec.centerY = cy;
        spec.cardW = 122.0f;
        spec.cardH = 164.0f;
        spec.cornerRadius = 8.0f;
        spec.tx = x;
        spec.ty = y;
        spec.rotateYDeg = ry;
        spec.scale = sc;
        spec.opacity = op;
        spec.isSelected = isCenter;
        spec.ringWidth = isCenter ? 2.0f : 1.0f;
        spec.ringColor = isCenter ? ColorRGBA{0x7d, 0xd3, 0xfc, 255}
                                  : ColorRGBA{255, 255, 255, 64};
        if (isCenter) {
          spec.glowRadius = 28.0f;
          spec.glowColor = {56, 189, 248, 153};
        }
        spec.drawReflection = (depthNorm > 0.45f) && (edgeFade > 0.02f);
        spec.reflectionOpacity = 0.88f * edgeFade;
        spec.zOrder = depthNorm * 50.0f;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::Cascade) {
      float cy = mainMidY - 22.0f + stageTy;
      float fc = static_cast<float>(count);
      for (int i = 0; i < count; ++i) {
        float off = static_cast<float>(i) - anim_.animSelectedIdx;
        while (off < -0.95f) off += fc;
        while (off >= fc - 0.95f) off -= fc;
        if (off < -0.90f || off > 5.85f) continue;

        bool isFront = (i == safeIdx);
        float blendFront = (off >= 0.0f)
                               ? std::max(0.0f, 1.0f - off)
                               : std::max(0.0f, 1.0f + off * 0.4f);
        float peelFade = (off < 0.0f) ? std::clamp(1.0f + off / 0.88f, 0.0f, 1.0f) : 1.0f;
        float backFade = (off > 5.0f) ? std::clamp((5.85f - off) / 0.85f, 0.0f, 1.0f) : 1.0f;

        float tx = (off >= 0.0f) ? (-115.0f + off * 76.0f) : (-115.0f + off * 96.0f);
        float ty = std::max(0.0f, off) * 2.0f;
        float tz = (off >= 0.0f) ? (90.0f - off * 55.0f) : (90.0f - off * 65.0f);
        float baseSc = std::max(0.70f, 0.92f - std::max(0.0f, off) * 0.06f);
        float frontSc = 1.05f + std::max(0.0f, -off) * 0.08f;
        float sc = (frontSc * blendFront + baseSc * (1.0f - blendFront)) * stageScale;
        float op = std::max(0.35f, 1.0f - std::max(0.0f, off) * 0.13f) * peelFade * backFade * stageAlpha;

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = LOGICAL_W * 0.5f;
        spec.centerY = cy;
        spec.cardW = 138.0f;
        spec.cardH = 184.0f;
        spec.cornerRadius = 12.0f;
        spec.tx = tx;
        spec.ty = ty;
        spec.tz = tz;
        spec.rotateYDeg = 16.0f;
        spec.scale = sc;
        spec.opacity = op;
        spec.isSelected = isFront;
        spec.ringWidth = (isFront || blendFront > 0.5f) ? 2.0f : 1.0f;
        spec.ringColor = (isFront || blendFront > 0.5f)
                             ? ColorRGBA{0x38, 0xbd, 0xf8, 255}
                             : ColorRGBA{255, 255, 255, 64};
        if (isFront || blendFront > 0.5f) {
          spec.glowRadius = 30.0f;
          spec.glowColor = {56, 189, 248, 133};
        } else {
          spec.glowRadius = 22.0f;
          spec.glowOffsetY = 10.0f;
          spec.glowColor = {0, 0, 0, 170};
        }
        spec.drawReflection = true;
        spec.reflectionOpacity = 0.90f * peelFade * backFade;
        spec.zOrder = 40.0f - off;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::Sphere) {
      float cy = mainMidY - 18.0f + stageTy;
      for (int i = 0; i < count; ++i) {
        const std::string& bid = ctx.filteredBooks[i].id;
        auto itPose = anim_.sphereCurPoses.find(bid);
        SphereBookPose pose = (itPose != anim_.sphereCurPoses.end())
                                  ? itPose->second
                                  : computeSphereTargetPose(i, count, safeIdx, anim_.animSphereTilt);
        if (pose.opacity <= 0.005f) continue;
        float cBlend = std::clamp(pose.centerBlend, 0.0f, 1.0f);

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = LOGICAL_W * 0.5f;
        spec.centerY = cy;
        spec.cardW = 114.0f;
        spec.cardH = 154.0f;
        spec.cornerRadius = 8.0f;
        spec.tx = pose.x;
        spec.ty = pose.y;
        spec.scale = pose.scale * stageScale;
        spec.opacity = pose.opacity * stageAlpha;
        spec.isSelected = (cBlend > 0.5f);
        spec.ringWidth = 1.0f + 1.0f * cBlend;
        spec.ringColor = ColorRGBA{
            0x7d, 0xd3, 0xfc,
            static_cast<uint8_t>(std::round(89.0f + 166.0f * cBlend))};
        if (cBlend > 0.02f) {
          spec.glowRadius = 32.0f * cBlend;
          spec.glowColor = {56, 189, 248, static_cast<uint8_t>(std::round(166.0f * cBlend))};
        }
        spec.drawReflection = (pose.reflOpacity > 0.02f);
        spec.reflectionOpacity = pose.reflOpacity;
        spec.zOrder = pose.zOrder;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::FanDeck) {
      float cy = mainMidY - 22.0f + stageTy;
      for (int i = 0; i < count; ++i) {
        float offset = static_cast<float>(i) - anim_.animSelectedIdx;
        if (std::fabs(offset) > 3.6f) continue;
        float absO = std::fabs(offset);
        bool isCenter = (i == safeIdx);
        float blendCenter = std::max(0.0f, 1.0f - absO);

        float tx = offset * 76.0f;
        float ty = absO * absO * 7.0f;
        float rz = offset * 7.5f;
        float sc = (1.05f * blendCenter + std::max(0.76f, 0.94f - absO * 0.06f) * (1.0f - blendCenter)) * stageScale;
        float op = (1.0f * blendCenter + std::max(0.54f, 0.92f - absO * 0.13f) * (1.0f - blendCenter)) * stageAlpha;

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = LOGICAL_W * 0.5f;
        spec.centerY = cy;
        spec.cardW = 130.0f;
        spec.cardH = 176.0f;
        spec.cornerRadius = 16.0f;
        spec.tx = tx;
        spec.ty = ty;
        spec.rotateZDeg = rz;
        spec.scale = sc;
        spec.opacity = op;
        spec.isSelected = isCenter;
        spec.ringWidth = isCenter ? 2.0f : 1.0f;
        spec.ringColor = isCenter ? ColorRGBA{255, 255, 255, 217}
                                  : ColorRGBA{255, 255, 255, 51};
        if (isCenter) {
          spec.glowRadius = 36.0f;
          spec.glowOffsetY = 18.0f;
          spec.glowColor = {0, 0, 0, 217};
        } else {
          spec.glowRadius = 20.0f;
          spec.glowOffsetY = 10.0f;
          spec.glowColor = {0, 0, 0, 150};
        }
        spec.drawReflection = (absO <= 3.6f);
        spec.reflectionOpacity = 0.85f * blendCenter + std::max(0.16f, 0.78f - absO * 0.21f) * (1.0f - blendCenter);
        spec.zOrder = 30.0f - absO;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::Spotlight) {
      float cy = mainMidY - 22.0f + stageTy;
      for (int i = 0; i < count; ++i) {
        float offset = static_cast<float>(i) - anim_.animSelectedIdx;
        if (std::fabs(offset) > 3.6f) continue;
        float absO = std::fabs(offset);
        bool isCenter = (i == safeIdx);
        float blendCenter = std::max(0.0f, 1.0f - absO);

        float tx = offset * 124.0f;
        float sc = (1.07f * blendCenter + std::max(0.64f, 0.88f - absO * 0.12f) * (1.0f - blendCenter)) * stageScale;
        float br = 1.0f * blendCenter + std::max(0.36f, 0.72f - absO * 0.16f) * (1.0f - blendCenter);

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = LOGICAL_W * 0.5f;
        spec.centerY = cy;
        spec.cardW = 132.0f;
        spec.cardH = 178.0f;
        spec.cornerRadius = 12.0f;
        spec.tx = tx;
        spec.scale = sc;
        spec.opacity = stageAlpha;
        spec.brightness = br;
        spec.isSelected = isCenter;
        spec.ringWidth = isCenter ? 2.0f : 1.0f;
        spec.ringColor = isCenter ? ColorRGBA{255, 255, 255, 140}
                                  : ColorRGBA{255, 255, 255, 38};
        if (isCenter) {
          spec.glowRadius = 42.0f;
          spec.glowOffsetY = 20.0f;
          spec.glowColor = {0, 0, 0, 230};
        }
        spec.drawReflection = true;
        spec.reflectionOpacity = isCenter ? 0.90f : 0.55f;
        spec.zOrder = 30.0f - absO;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::Bookshelf) {
      // px-6 (24), pt-5 (20), pb-6 (24), gap-4 (16), grid px-4 (16), 5 cols
      constexpr float padX = 24.0f + 16.0f;
      constexpr float colGap = 16.0f;
      float innerW = LOGICAL_W - padX * 2.0f;
      float colW = (innerW - colGap * 4.0f) / 5.0f;
      constexpr float cardW = 96.0f;
      constexpr float cardH = 128.0f; // 3:4
      constexpr float rowSpacing = cardH + 4.0f + 12.0f + 16.0f; // pb-1 + h-3 plank + gap-4
      int totalRows = (count + 4) / 5;
      int curRow = safeIdx / 5;
      float contentH = 20.0f + totalRows * rowSpacing + 8.0f;
      float maxScroll = std::max(0.0f, contentH - mainH);

      float targetScroll = 0.0f;
      if (curRow == 0) targetScroll = 0.0f;
      else if (curRow >= totalRows - 1) targetScroll = maxScroll;
      else {
        float rowCenter = 20.0f + curRow * rowSpacing + cardH * 0.5f;
        targetScroll = std::clamp(rowCenter - mainH * 0.5f, 0.0f, maxScroll);
      }
      (void)targetScroll;

      for (int r = 0; r < totalRows; ++r) {
        float rowTop = MAIN_Y + 20.0f + r * rowSpacing - anim_.animScrollY + stageTy;
        float plankY = rowTop + cardH + 4.0f;
        if (plankY > MAIN_Y - 20.0f && rowTop < mainBottom + 20.0f) {
          shelfPlanks.push_back({plankY});
        }
      }

      for (int i = 0; i < count; ++i) {
        int r = i / 5;
        int c = i % 5;
        bool isSel = (i == safeIdx);
        float cx = padX + c * (colW + colGap) + colW * 0.5f;
        float cy = MAIN_Y + 20.0f + r * rowSpacing + cardH * 0.5f - anim_.animScrollY + stageTy;
        if (cy + cardH < MAIN_Y || cy - cardH > mainBottom) continue;

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = cx;
        spec.centerY = cy;
        spec.cardW = cardW;
        spec.cardH = cardH;
        spec.cornerRadius = 6.0f;
        spec.ty = isSel ? -8.0f : 0.0f;
        spec.scale = (isSel ? 1.06f : 1.0f) * stageScale;
        spec.opacity = (isSel ? 1.0f : 0.90f) * stageAlpha;
        spec.isSelected = isSel;
        spec.ringWidth = isSel ? 2.0f : 0.0f;
        spec.ringColor = {0xfc, 0xd3, 0x4d, 255}; // ring-amber-300
        if (isSel) {
          spec.glowRadius = 18.0f;
          spec.glowColor = {251, 191, 36, 97};
        } else {
          spec.glowRadius = 14.0f;
          spec.glowOffsetY = 6.0f;
          spec.glowColor = {0, 0, 0, 178};
        }
        spec.zOrder = isSel ? 10.0f : 1.0f;
        cards.push_back(spec);
      }
    } else if (ctx.viewMode == LibraryViewMode::Grid) {
      // px-6 (24), pt-4 (16), gap-3.5 (14)
      constexpr float padX = 24.0f;
      constexpr float gap = 14.0f;
      float colW = (LOGICAL_W - padX * 2.0f - gap * 4.0f) / 5.0f; // 141.6px
      constexpr float cardW = 118.0f;
      constexpr float cardH = 157.33f;
      constexpr float capGap = 6.0f; // mt-1.5
      constexpr float capH = 51.0f;
      constexpr float cellH = cardH + capGap + capH;
      constexpr float rowStep = cellH + gap;

      int totalRows = (count + 4) / 5;
      int curRow = safeIdx / 5;
      float contentH = 16.0f + totalRows * rowStep + 10.0f;
      float maxScroll = std::max(0.0f, contentH - mainH);

      float targetScroll = 0.0f;
      if (curRow == 0) targetScroll = 0.0f;
      else if (curRow >= totalRows - 1) targetScroll = maxScroll;
      else {
        float rowCenter = 16.0f + curRow * rowStep + cellH * 0.5f;
        targetScroll = std::clamp(rowCenter - mainH * 0.5f, 0.0f, maxScroll);
      }
      (void)targetScroll;

      for (int i = 0; i < count; ++i) {
        int r = i / 5;
        int c = i % 5;
        bool isSel = (i == safeIdx);
        float cellX = padX + c * (colW + gap);
        float cellTop = MAIN_Y + 16.0f + r * rowStep - anim_.animScrollY + stageTy;
        if (cellTop + cellH < MAIN_Y || cellTop > mainBottom) continue;

        float cx = cellX + colW * 0.5f;
        float cy = cellTop + cardH * 0.5f;

        CardDrawSpec spec;
        spec.book = &ctx.filteredBooks[i];
        spec.centerX = cx;
        spec.centerY = cy;
        spec.cardW = cardW;
        spec.cardH = cardH;
        spec.cornerRadius = 8.0f;
        spec.scale = (isSel ? 1.02f : 1.0f) * stageScale;
        spec.opacity = (isSel ? 1.0f : 0.85f) * stageAlpha;
        spec.isSelected = isSel;
        spec.ringWidth = isSel ? 2.0f : 1.0f;
        spec.ringColor = isSel ? ColorRGBA{0x38, 0xbd, 0xf8, 255}
                               : ColorRGBA{255, 255, 255, 38};
        if (isSel) {
          spec.glowRadius = 20.0f;
          spec.glowColor = {56, 189, 248, 115};
        }
        spec.zOrder = isSel ? 10.0f : 1.0f;
        cards.push_back(spec);

        gridCaptions.push_back({&ctx.filteredBooks[i], cellX, cellTop + cardH + capGap, colW, isSel});
      }
    }
  }

  // Draw bookshelf planks behind books if Bookshelf mode
  if (isBookshelf && !shelfPlanks.empty()) {
    nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());
    nvgSave(vg);
    nvgScissor(vg, 0, MAIN_Y, LOGICAL_W, mainH);
    nvgGlobalAlpha(vg, stageAlpha);
    for (const auto& sp : shelfPlanks) {
      float sx = 24.0f;
      float sw = LOGICAL_W - 48.0f;
      // Drop shadow below plank
      NVGpaint sh = nvgLinearGradient(vg, 0, sp.shelfY + 12.0f, 0, sp.shelfY + 30.0f,
                                      gfx.ui(0, 0, 0, 180), gfx.ui(0, 0, 0, 0));
      nvgBeginPath(vg);
      nvgRect(vg, sx, sp.shelfY + 12.0f, sw, 18.0f);
      nvgFillPaint(vg, sh);
      nvgFill(vg);

      // Wood plank gradient #664632 -> #432b1d -> #23150d
      NVGpaint wood = nvgLinearGradient(vg, 0, sp.shelfY, 0, sp.shelfY + 12.0f,
                                        gfx.ui(0x66, 0x46, 0x32, 255),
                                        gfx.ui(0x23, 0x15, 0x0d, 255));
      nvgBeginPath(vg);
      nvgRoundedRect(vg, sx, sp.shelfY, sw, 12.0f, 2.0f);
      nvgFillPaint(vg, wood);
      nvgFill(vg);

      Gfx::drawFlushRect(vg, sx, sp.shelfY, sw, 12.0f, 2.0f,
                         nvgRGBA(0, 0, 0, 0), gfx.ui(253, 230, 138, 31), 1.0f, true);
    }
    nvgRestore(vg);
    nvgEndFrame(vg);
  }

  // Draw 3D Cards directly via GLES2 perspective pipeline
  gfx.drawBookCards3D(cards, 0.0f, MAIN_Y, LOGICAL_W, mainH);

  // =========================================================================
  // PHASE 3: Foreground UI (Grid captions, Dots, Empty State, TopBar, Switcher,
  //          CaptionBar, Hints Footer, Toast)
  // =========================================================================
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  // 3a. Scissored stage foreground elements
  nvgSave(vg);
  nvgScissor(vg, 0, MAIN_Y, LOGICAL_W, mainH);
  nvgGlobalAlpha(vg, stageAlpha);

  if (count == 0) {
    float cx = LOGICAL_W * 0.5f;
    float cy = mainMidY - 12.0f;
    drawIcon(vg, IconId::Library, cx - 18.0f, cy - 36.0f, 36.0f, gfx.ui(148, 163, 184, 102), 1.8f);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 14.0f);
    nvgFillColor(vg, gfx.ui(0xcb, 0xd5, 0xe1, 255));
    const char* emptyTitle =
        ctx.activeFolder == "favorites"
            ? "Chưa có sách Yêu thích nào"
            : ctx.activeFolder == "all"
                ? "Thư mục /storage/roms/books/ đang trống"
                : "Thư mục này chưa có cuốn sách nào";
    nvgText(vg, cx, cy + 8.0f, emptyTitle, nullptr);

    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 12.0f);
    nvgFillColor(vg, gfx.ui(0x64, 0x74, 0x8b, 255));
    const char* emptySub =
        ctx.activeFolder == "favorites"
            ? "Chọn một cuốn sách rồi bấm [X] → [Y] để thêm vào Yêu thích"
            : ctx.activeFolder == "all"
                ? "Hãy chép file .epub, .cbz, .pdf hoặc .txt vào thẻ nhớ (roms/books/) rồi bấm [Start] → Quét lại"
                : "Bấm L1 / R1 để chuyển sang thư mục khác";
    nvgText(vg, cx, cy + 30.0f, emptySub, nullptr);
  } else {
    // Grid captions below covers
    for (const auto& gc : gridCaptions) {
      NVGcolor bg = gfx.ui(gc.selected ? nvgRGBA(15, 23, 42, 242) : nvgRGBA(14, 19, 28, 230));
      NVGcolor bd = gfx.ui(gc.selected ? nvgRGBA(56, 189, 248, 140) : nvgRGBA(255, 255, 255, 20));
      float capH = 51.0f;
      Gfx::drawFlushRect(vg, gc.x, gc.y, gc.w, capH, 6.0f, bg, bd, 1.0f, true);

      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
      nvgFontFace(vg, "sans-semi");
      nvgFontSize(vg, 10.0f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
      Gfx::drawTextTruncated(vg, gc.x + 8.0f, gc.y + 4.5f, gc.w - 16.0f, gc.book->title);

      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 9.0f);
      const char* fmt = formatLabel(gc.book->format);
      float fb[4];
      nvgTextBounds(vg, 0, 0, fmt, nullptr, fb);
      float fmtW = fb[2] - fb[0];
      nvgFillColor(vg, gfx.ui(125, 211, 252, 230));
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
      nvgText(vg, gc.x + gc.w - 8.0f, gc.y + 19.0f, fmt, nullptr);

      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 9.0f);
      nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
      Gfx::drawTextTruncated(vg, gc.x + 8.0f, gc.y + 19.0f, gc.w - 20.0f - fmtW, gc.book->author);

      int pct = static_cast<int>(std::round((static_cast<float>(gc.book->currentPage + 1) /
                                             std::max(1, gc.book->totalPages)) *
                                            100.0f));
      char pgBuf[32], pctBuf[16];
      std::snprintf(pgBuf, sizeof(pgBuf), "%d/%d", gc.book->currentPage + 1, gc.book->totalPages);
      std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", pct);
      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 8.5f);
      nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
      nvgText(vg, gc.x + 8.0f, gc.y + 34.0f, pgBuf, nullptr);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
      nvgText(vg, gc.x + gc.w - 8.0f, gc.y + 34.0f, pctBuf, nullptr);
    }

    // Dots pill for FanDeck and Spotlight
    if (ctx.viewMode == LibraryViewMode::FanDeck || ctx.viewMode == LibraryViewMode::Spotlight) {
      bool isSpot = (ctx.viewMode == LibraryViewMode::Spotlight);
      float activeDotW = isSpot ? 20.0f : 16.0f;
      int maxDots = std::min(count, 24);
      float totalDotsW = (maxDots - 1) * 6.0f + activeDotW + std::max(0, maxDots - 1) * 6.0f;
      float pillW = totalDotsW + 24.0f;
      float pillH = 14.0f;
      float pillX = (LOGICAL_W - pillW) * 0.5f;
      float pillY = mainMidY + 106.0f + stageTy;
      Gfx::drawFlushRect(vg, pillX, pillY, pillW, pillH, 7.0f,
                         gfx.ui(255, 255, 255, 20), nvgRGBA(0, 0, 0, 0), 0.0f);
      float dx = pillX + 12.0f;
      float dy = pillY + 4.0f;
      int startDot = 0;
      if (count > maxDots) {
        startDot = std::clamp(safeIdx - maxDots / 2, 0, count - maxDots);
      }
      for (int j = 0; j < maxDots; ++j) {
        int bIdx = startDot + j;
        bool isSel = (bIdx == safeIdx);
        float dw = isSel ? activeDotW : 6.0f;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, dx, dy, dw, 6.0f, 3.0f);
        nvgFillColor(vg, gfx.ui(isSel ? nvgRGBA(255, 255, 255, 255) : nvgRGBA(255, 255, 255, 76)));
        nvgFill(vg);
        dx += dw + 6.0f;
      }
    }
  }
  nvgRestore(vg);

  // 3b. UNIFIED TOP BAR (h-10 = 40px)
  nvgBeginPath(vg);
  nvgRect(vg, 0, 0, LOGICAL_W, TOP_H);
  nvgFillColor(vg, gfx.ui(0, 0, 0, 102));
  nvgFill(vg);
  nvgBeginPath(vg);
  nvgMoveTo(vg, 0, TOP_H - 0.5f);
  nvgLineTo(vg, LOGICAL_W, TOP_H - 0.5f);
  nvgStrokeColor(vg, gfx.ui(255, 255, 255, 20));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);

  // Left logo + CozyRead
  Gfx::drawFlushRect(vg, 16.0f, 8.0f, 24.0f, 24.0f, 6.0f,
                     gfx.ui(14, 165, 233, 38), gfx.ui(56, 189, 248, 76), 1.0f, true);
  drawIcon(vg, IconId::Library, 21.0f, 13.0f, 14.0f, gfx.ui(125, 211, 252, 255), 2.0f);

  nvgFontFace(vg, "display");
  nvgFontSize(vg, 14.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
  nvgText(vg, 48.0f, 20.0f, "CozyRead", nullptr);

  // Centered Circular Folder Ribbon (x = 152..660, width = 508)
  constexpr float navX = 152.0f;
  constexpr float navW = LOGICAL_W - navX * 2.0f;
  int totalF = static_cast<int>(ctx.folderTabs.size());
  if (totalF > 0) {
    int activeF = 0;
    for (int i = 0; i < totalF; ++i) {
      if (ctx.folderTabs[i].id == ctx.activeFolder) {
        activeF = i;
        break;
      }
    }
    int halfSpan = totalF <= 1 ? 0 : (totalF <= 3 ? 1 : 6);
    float slidePx = 0.0f;
    if (anim_.folderSlideElapsed < 1.0f) {
      float p = Gfx::cubicBezier(anim_.folderSlideElapsed, 0.22f, 1.0f, 0.36f, 1.0f);
      slidePx = anim_.folderSlideStartPx * (1.0f - p);
    }

    float centerBtnW = measureFolderButtonW(vg, ctx.folderTabs[activeF].label);
    float centerBtnX = LOGICAL_W * 0.5f - centerBtnW * 0.5f + slidePx;

    auto drawFolderTab = [&](int off, float bx, float bw) {
      int tabIdx = ((activeF + off) % totalF + totalF) % totalF;
      const auto& tab = ctx.folderTabs[tabIdx];
      float tabCx = bx + bw * 0.5f;
      float tNorm = (tabCx - navX) / navW; // 0..1
      float edgeMask = 1.0f;
      if (tNorm <= 0.0f || tNorm >= 1.0f) edgeMask = 0.0f;
      else if (tNorm < 0.08f) edgeMask = 0.55f * (tNorm / 0.08f);
      else if (tNorm < 0.20f) edgeMask = 0.55f + 0.45f * ((tNorm - 0.08f) / 0.12f);
      else if (tNorm > 0.92f) edgeMask = 0.55f * ((1.0f - tNorm) / 0.08f);
      else if (tNorm > 0.80f) edgeMask = 0.55f + 0.45f * ((0.92f - tNorm) / 0.12f);
      if (edgeMask <= 0.01f) return;

      bool isCenter = (off == 0);
      int absOff = std::abs(off);
      NVGcolor fillCol = isCenter ? gfx.ui(14, 165, 233, static_cast<uint8_t>(51 * edgeMask))
                                  : nvgRGBA(0, 0, 0, 0);
      NVGcolor ringCol = isCenter ? gfx.ui(56, 189, 248, static_cast<uint8_t>(128 * edgeMask))
                                  : nvgRGBA(0, 0, 0, 0);
      if (isCenter) {
        Gfx::drawFlushRect(vg, bx, 8.5f, bw, 23.0f, 6.0f, fillCol, ringCol, 1.0f, true);
      }

      NVGcolor txtCol = gfx.ui(isCenter
                                   ? nvgRGBA(0xba, 0xe6, 0xfd, static_cast<uint8_t>(255 * edgeMask))
                                   : absOff == 1
                                       ? nvgRGBA(0xcb, 0xd5, 0xe1, static_cast<uint8_t>(230 * edgeMask))
                                       : absOff == 2
                                           ? nvgRGBA(0x94, 0xa3, 0xb8, static_cast<uint8_t>(191 * edgeMask))
                                           : nvgRGBA(0x94, 0xa3, 0xb8, static_cast<uint8_t>(128 * edgeMask)));
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 10.5f);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, txtCol);
      nvgText(vg, bx + bw * 0.5f, 20.0f, tab.label.c_str(), nullptr);
    };

    nvgSave(vg);
    nvgScissor(vg, navX, 0, navW, TOP_H);
    drawFolderTab(0, centerBtnX, centerBtnW);

    float leftCursor = centerBtnX - 6.0f;
    for (int off = -1; off >= -halfSpan; --off) {
      int tabIdx = ((activeF + off) % totalF + totalF) % totalF;
      float bw = measureFolderButtonW(vg, ctx.folderTabs[tabIdx].label);
      float bx = leftCursor - bw;
      drawFolderTab(off, bx, bw);
      leftCursor = bx - 6.0f;
    }
    float rightCursor = centerBtnX + centerBtnW + 6.0f;
    for (int off = 1; off <= halfSpan; ++off) {
      int tabIdx = ((activeF + off) % totalF + totalF) % totalF;
      float bw = measureFolderButtonW(vg, ctx.folderTabs[tabIdx].label);
      drawFolderTab(off, rightCursor, bw);
      rightCursor += bw + 6.0f;
    }
    nvgRestore(vg);
  }

  // Right status block: sound + clock + battery
  drawBatteryBadge(gfx, vg, 796.0f, 20.0f, ctx.battery, ctx.timeSec);
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 11.0f);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(0xe2, 0xe8, 0xf0, 255));
  float batMeasure = 42.0f; // approx icon + 88% width + gap 12
  {
    char bbuf[16];
    std::snprintf(bbuf, sizeof(bbuf), "%d%%", std::clamp(ctx.battery.level, 0, 100));
    float bb[4];
    nvgTextBounds(vg, 0, 0, bbuf, nullptr, bb);
    batMeasure = (bb[2] - bb[0]) + 4.0f + 14.0f;
  }
  float clockRight = 796.0f - batMeasure - 12.0f;
  nvgText(vg, clockRight, 20.0f, ctx.clockText.c_str(), nullptr);
  float cb[4];
  nvgTextBounds(vg, 0, 0, ctx.clockText.c_str(), nullptr, cb);
  float clockW = cb[2] - cb[0];
  drawIcon(vg,
           ctx.settings.sfxEnabled ? IconId::Volume2 : IconId::VolumeX,
           clockRight - clockW - 12.0f - 14.0f,
           13.0f,
           14.0f,
           gfx.ui(ctx.settings.sfxEnabled ? nvgRGBA(125, 211, 252, 255) : nvgRGBA(100, 116, 139, 255)),
           2.0f);

  // 3c. COMPACT VIEW SWITCHER BAR (y = 48 .. 72)
  const ViewModeInfo* vModes = getViewModes();
  const IconId vIcons[8] = {
    IconId::Columns3, IconId::Disc, IconId::Layers, IconId::Globe,
    IconId::Sparkles, IconId::Columns3Rotated, IconId::Library, IconId::LayoutGrid
  };

  float pillItemW[8];
  float labelW[8];
  float totalInnerW = 4.0f; // p-0.5 (2px left + 2px right)
  nvgFontFace(vg, "sans-semi");
  nvgFontSize(vg, 10.0f);
  for (int i = 0; i < 8; ++i) {
    float lb[4];
    nvgTextBounds(vg, 0, 0, vModes[i].shortLabel, nullptr, lb);
    labelW[i] = lb[2] - lb[0];
    float t = anim_.modeExpand[i];
    float pxSide = 8.0f + 2.0f * t; // px-2 -> px-2.5
    pillItemW[i] = pxSide * 2.0f + 14.0f + (labelW[i] + 4.0f) * t;
    totalInnerW += pillItemW[i];
    if (i < 7) totalInnerW += 2.0f; // gap-0.5
  }

  float barLeft = (LOGICAL_W - totalInnerW) * 0.5f;
  float barY = 48.0f;
  // Left & Right Chevron circles (24x24, gap-2 = 8px)
  nvgBeginPath(vg);
  nvgCircle(vg, barLeft - 8.0f - 12.0f, barY + 12.0f, 12.0f);
  nvgFillColor(vg, gfx.ui(255, 255, 255, 20));
  nvgFill(vg);
  drawIcon(vg, IconId::ChevronLeft, barLeft - 8.0f - 19.0f, barY + 5.0f, 14.0f, gfx.ui(203, 213, 225, 255));

  nvgBeginPath(vg);
  nvgCircle(vg, barLeft + totalInnerW + 8.0f + 12.0f, barY + 12.0f, 12.0f);
  nvgFillColor(vg, gfx.ui(255, 255, 255, 20));
  nvgFill(vg);
  drawIcon(vg, IconId::ChevronRight, barLeft + totalInnerW + 8.0f + 5.0f, barY + 5.0f, 14.0f, gfx.ui(203, 213, 225, 255));

  Gfx::drawFlushRect(vg, barLeft, barY, totalInnerW, 26.0f, 8.0f,
                     gfx.ui(255, 255, 255, 15), gfx.ui(255, 255, 255, 26), 1.0f, true);

  float bx = barLeft + 2.0f;
  for (int i = 0; i < 8; ++i) {
    float t = anim_.modeExpand[i];
    bool isAct = (i == static_cast<int>(ctx.viewMode));
    if (isAct || t > 0.02f) {
      NVGcolor bg = gfx.ui(14, 165, 233, static_cast<uint8_t>(255 * t));
      if (bg.a > 0.01f) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bx, barY + 2.0f, pillItemW[i], 22.0f, 6.0f);
        nvgFillColor(vg, bg);
        nvgFill(vg);
      }
    }
    float pxSide = 8.0f + 2.0f * t;
    NVGcolor icCol = gfx.ui(isAct ? nvgRGBA(2, 6, 23, 255) : nvgRGBA(203, 213, 225, 191));
    drawIcon(vg, vIcons[i], bx + pxSide, barY + 6.0f, 14.0f, icCol, 2.0f);

    if (t > 0.05f) {
      nvgSave(vg);
      nvgScissor(vg, bx + pxSide + 14.0f, barY, (labelW[i] + 5.0f) * t, 26.0f);
      nvgFontFace(vg, "sans-semi");
      nvgFontSize(vg, 10.0f);
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(2, 6, 23, static_cast<uint8_t>(255 * t)));
      nvgText(vg, bx + pxSide + 18.0f, barY + 13.0f, vModes[i].shortLabel, nullptr);
      nvgRestore(vg);
    }

    bx += pillItemW[i] + 2.0f;
  }

  // 3d. ACTIVE BOOK CAPTION BAR
  if (activeBook) {
    float capY = mainBottom;
    nvgBeginPath(vg);
    nvgRect(vg, 0, capY, LOGICAL_W, captionH);
    nvgFillColor(vg, gfx.ui(0x0b, 0x0f, 0x17, 242));
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgMoveTo(vg, 0, capY + 0.5f);
    nvgLineTo(vg, LOGICAL_W, capY + 0.5f);
    nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    int pct = static_cast<int>(std::round((static_cast<float>(activeBook->currentPage + 1) /
                                           std::max(1, activeBook->totalPages)) *
                                          100.0f));
    char rightStr[96];
    std::snprintf(rightStr, sizeof(rightStr), "%s  ·  Trang %d/%d (%d%%)",
                  formatLabel(activeBook->format), activeBook->currentPage + 1,
                  activeBook->totalPages, pct);
    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
    nvgText(vg, LOGICAL_W - 20.0f, capY + captionH * 0.5f, rightStr, nullptr);

    float rb[4];
    nvgTextBounds(vg, 0, 0, rightStr, nullptr, rb);
    float maxLeftW = (LOGICAL_W - 40.0f) - (rb[2] - rb[0]) - 16.0f;

    // Left: Title · Author · Folder
    float lx = 20.0f;
    float cyCap = capY + captionH * 0.5f;
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

    // Reserve space for folderName
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 12.0f);
    float fb[4];
    nvgTextBounds(vg, 0, 0, activeBook->folderName.c_str(), nullptr, fb);
    float folderW = fb[2] - fb[0];

    float availTitleAuthor = std::max(80.0f, maxLeftW - folderW - 28.0f);
    nvgFontFace(vg, "sans-semi");
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    std::string titleCut = Gfx::truncateEllipsis(vg, activeBook->title, availTitleAuthor * 0.62f);
    nvgText(vg, lx, cyCap, titleCut.c_str(), nullptr);
    float tb[4];
    nvgTextBounds(vg, 0, 0, titleCut.c_str(), nullptr, tb);
    lx += (tb[2] - tb[0]) + 8.0f;

    nvgFontFace(vg, "sans");
    nvgFillColor(vg, gfx.ui(100, 116, 139, 255));
    nvgText(vg, lx, cyCap, "·", nullptr);
    lx += 11.0f;

    float remForAuthor = std::max(30.0f, (20.0f + availTitleAuthor) - lx);
    nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
    std::string authCut = Gfx::truncateEllipsis(vg, activeBook->author, remForAuthor);
    nvgText(vg, lx, cyCap, authCut.c_str(), nullptr);
    float ab[4];
    nvgTextBounds(vg, 0, 0, authCut.c_str(), nullptr, ab);
    lx += (ab[2] - ab[0]) + 8.0f;

    nvgFillColor(vg, gfx.ui(100, 116, 139, 255));
    nvgText(vg, lx, cyCap, "·", nullptr);
    lx += 11.0f;

    nvgFillColor(vg, gfx.ui(125, 211, 252, 230));
    nvgText(vg, lx, cyCap, activeBook->folderName.c_str(), nullptr);
  }

  // 3e. UNIFIED BOTTOM HINTS BAR (h-8 = 32px)
  if (ctx.settings.showHints) {
    float fy = LOGICAL_H - footerH;
    nvgBeginPath(vg);
    nvgRect(vg, 0, fy, LOGICAL_W, footerH);
    nvgFillColor(vg, gfx.ui(0, 0, 0, 140));
    nvgFill(vg);
    nvgBeginPath(vg);
    nvgMoveTo(vg, 0, fy + 0.5f);
    nvgLineTo(vg, LOGICAL_W, fy + 0.5f);
    nvgStrokeColor(vg, gfx.ui(255, 255, 255, 15));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    nvgSave(vg);
    nvgGlobalAlpha(vg, 0.60f);
    float cyF = fy + footerH * 0.5f;

    auto drawHint = [&](float hx, const char* key, NVGcolor keyCol, IconId ic, NVGcolor icCol, float icSz = 12.0f) -> float {
      nvgFontFace(vg, "mono-semi");
      nvgFontSize(vg, 10.0f);
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(keyCol));
      nvgText(vg, hx, cyF, key, nullptr);
      float kb[4];
      nvgTextBounds(vg, 0, 0, key, nullptr, kb);
      float kw = kb[2] - kb[0];
      drawIcon(vg, ic, hx + kw + 4.0f, cyF - icSz * 0.5f, icSz, gfx.ui(icCol), 2.0f);
      return hx + kw + 4.0f + icSz + 12.0f;
    };

    float hx = 16.0f;
    hx = drawHint(hx, "[D-Pad]",  nvgRGBA(203, 213, 225, 204), IconId::Move,              nvgRGBA(148, 163, 184, 191));
    hx = drawHint(hx, "[L1/R1]",  nvgRGBA(203, 213, 225, 204), IconId::Folder,            nvgRGBA(148, 163, 184, 191));
    hx = drawHint(hx, "[L2/R2]",  nvgRGBA(203, 213, 225, 204), IconId::ChevronsLeftRight, nvgRGBA(148, 163, 184, 191), 14.0f);
    hx = drawHint(hx, "[A]",      nvgRGBA(110, 231, 183, 191), IconId::BookOpen,          nvgRGBA(110, 231, 183, 191));
    hx = drawHint(hx, "[B]",      nvgRGBA(253, 164, 175, 191), IconId::Search,            nvgRGBA(253, 164, 175, 191));
    hx = drawHint(hx, "[Y]",      nvgRGBA(252, 211, 77, 191),  IconId::Layers,            nvgRGBA(252, 211, 77, 191));
    hx = drawHint(hx, "[X]",      nvgRGBA(125, 211, 252, 191), IconId::Info,              nvgRGBA(125, 211, 252, 191));

    // Right side: [Start] + Settings, [Select] + Power
    float rx = LOGICAL_W - 16.0f;
    auto drawHintRight = [&](const char* key, IconId ic, NVGcolor icCol) {
      drawIcon(vg, ic, rx - 14.0f, cyF - 7.0f, 14.0f, gfx.ui(icCol), 2.0f);
      nvgFontFace(vg, "mono-semi");
      nvgFontSize(vg, 10.0f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(203, 213, 225, 191));
      nvgText(vg, rx - 18.0f, cyF, key, nullptr);
      float kb[4];
      nvgTextBounds(vg, 0, 0, key, nullptr, kb);
      rx -= (kb[2] - kb[0]) + 18.0f + 12.0f;
    };
    drawHintRight("[Select]", IconId::Power,    nvgRGBA(251, 113, 133, 191));
    drawHintRight("[Start]",  IconId::Settings, nvgRGBA(125, 211, 252, 191));

    // Inline system telemetry beside [Start] (unboxed monospace tabular nums)
    {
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

      float maxStatsW = std::max(40.0f, rx - (hx + 4.0f));
      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 9.5f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(186, 200, 218, 225));
      std::string fitStats = Gfx::truncateEllipsis(vg, statsText, maxStatsW);
      nvgText(vg, rx, cyF, fitStats.c_str(), nullptr);
    }

    nvgRestore(vg);
  }

  // 3f. OSD TOAST (top-3 right-4 inside <main>)
  if (!ctx.toastText.empty()) {
    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 11.0f);
    float tb[4];
    nvgTextBounds(vg, 0, 0, ctx.toastText.c_str(), nullptr, tb);
    float tw = (tb[2] - tb[0]) + 24.0f; // px-3
    float th = 26.0f;
    float tx = LOGICAL_W - 16.0f - tw;
    float ty = MAIN_Y + 12.0f;
    Gfx::drawFlushRect(vg, tx, ty, tw, th, 8.0f,
                       gfx.ui(2, 6, 23, 178), gfx.ui(56, 189, 248, 89), 1.0f, true);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(224, 242, 254, 255));
    nvgText(vg, tx + 12.0f, ty + th * 0.5f, ctx.toastText.c_str(), nullptr);
  }

  nvgEndFrame(vg);
}

} // namespace cozy
