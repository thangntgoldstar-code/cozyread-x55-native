#include "Modals.hpp"
#include "Icons.hpp"
#include "Search.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cozy {

const char* KEYBOARD_ROWS[4][10] = {
  {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
  {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"},
  {"A", "S", "D", "F", "G", "H", "J", "K", "L", "⌫"},
  {"Z", "X", "C", "V", "B", "N", "M", "SPACE", "CLEAR", "OK"},
};

namespace {

const std::pair<const char*, const char*> CONTROL_ROWS_LIBRARY[8] = {
  {"D-Pad / Analog Trái", "Di chuyển chọn sách"},
  {"L1 / R1", "Chuyển nhanh Tab Thư mục"},
  {"L2 / R2", "Nhảy nhanh ±10 cuốn sách"},
  {"Nút A", "Mở đọc cuốn sách đang chọn"},
  {"Nút B", "Tìm sách (Bàn phím / Chữ đầu)"},
  {"Nút Y", "Đổi 8 kiểu giao diện 2D / 3D"},
  {"Nút X", "Thông tin & Thêm Yêu thích"},
  {"Select / Start", "Thoát app / Mở Cài đặt"},
};

const std::pair<const char*, const char*> CONTROL_ROWS_READER[9] = {
  {"D-Pad Trái / Phải", "Lật trang (hoặc soi góc Zoom)"},
  {"D-Pad Lên / Xuống", "Tua 10% (hoặc soi góc Zoom)"},
  {"Analog Phải (R3)", "Zoom: 100 → 125 → 150 → 200 → 300%"},
  {"L1 / R1", "Nhảy Chương trước / Chương sau"},
  {"L2 / R2", "Giảm / Tăng độ sáng"},
  {"L2 + R2 (cùng lúc)", "Đánh dấu / Gỡ đánh dấu trang"},
  {"Nút A", "Xoay màn hình 0° / 90° / 180° / 270°"},
  {"Nút Select", "Ẩn / Hiện thanh trạng thái"},
  {"Nút X / Y / Start", "Đổi 1↔2 trang · Mục lục · Tùy chỉnh"},
};

float smoothDecay(float cur, float target, float speed, float dt) {
  float f = 1.0f - std::exp(-speed * dt);
  return cur + (target - cur) * f;
}

void drawCoverThumbInNvg(Gfx& gfx,
                         const BookItem& book,
                         float x,
                         float y,
                         float w,
                         float h,
                         float r) {
  int img = gfx.ensureBookCoverImage(book);
  NVGcontext* vg = gfx.vg();
  if (img > 0) {
    NVGpaint pat = nvgImagePattern(vg, x, y, w, h, 0.0f, img, 1.0f);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillPaint(vg, pat);
    nvgFill(vg);
    Gfx::drawFlushRect(vg, x, y, w, h, r, nvgRGBA(0, 0, 0, 0),
                       nvgRGBA(255, 255, 255, 38), 1.0f, true);
  }
}

} // namespace

void ModalsRenderer::resetPopIf(bool& wasOpen, bool isOpen) {
  if (isOpen && !wasOpen) {
    modalPopElapsed_ = 0.0f;
  }
  wasOpen = isOpen;
}

void ModalsRenderer::update(float dt,
                            bool searchOpen,
                            bool infoOpen,
                            bool settingsOpen,
                            bool exitOpen,
                            float /*bookOpenElapsed*/) {
  resetPopIf(wasSearchOpen_, searchOpen);
  resetPopIf(wasInfoOpen_, infoOpen);
  resetPopIf(wasSettingsOpen_, settingsOpen);
  resetPopIf(wasExitOpen_, exitOpen);

  lastDt_ = std::clamp(dt, 0.001f, 0.05f);
  if (modalPopElapsed_ < 1.0f) {
    modalPopElapsed_ = std::min(1.0f, modalPopElapsed_ + dt / 0.22f);
  }
}

bool ModalsRenderer::isAnimating(bool settingsOpen, bool isRescanning) const {
  if (modalPopElapsed_ < 1.0f) return true;
  if (settingsOpen && (isRescanning || std::fabs(settingsBodyH_ - settingsTargetBodyH_) > 0.25f)) {
    return true;
  }
  return false;
}

void ModalsRenderer::renderSearchModal(Gfx& gfx,
                                       const std::string& query,
                                       const std::vector<const BookItem*>& results,
                                       int selectedResultIndex,
                                       int keyRow,
                                       int keyCol,
                                       const std::string& activeFolderLabel,
                                       float timeSec) {
  NVGcontext* vg = gfx.vg();
  // Pre-warm cover FBOs for visible search results before beginFrame
  int count = static_cast<int>(results.size());
  int safeIdx = count > 0 ? std::clamp(selectedResultIndex, 0, count - 1) : 0;
  for (int i = std::max(0, safeIdx - 4); i < std::min(count, safeIdx + 5); ++i) {
    gfx.ensureBookCoverImage(*results[i]);
  }

  float popP = Gfx::cubicBezier(modalPopElapsed_, 0.16f, 1.0f, 0.30f, 1.0f);
  float sc = 0.93f + 0.07f * popP;
  float ty = 8.0f * (1.0f - popP);

  glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  // Backdrop bg-black/72
  nvgBeginPath(vg);
  nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
  nvgFillColor(vg, gfx.ui(0, 0, 0, static_cast<uint8_t>(184 * popP)));
  nvgFill(vg);

  nvgSave(vg);
  nvgGlobalAlpha(vg, popP);
  nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f + ty);
  nvgScale(vg, sc, sc);
  nvgTranslate(vg, -LOGICAL_W * 0.5f, -LOGICAL_H * 0.5f);

  constexpr float mw = 660.0f;
  constexpr float mh = 396.0f;
  float mx = (LOGICAL_W - mw) * 0.5f;
  float my = (LOGICAL_H - mh) * 0.5f;

  // Box shadow + panel
  Gfx::drawFlushRect(vg, mx, my, mw, mh, 12.0f,
                     gfx.ui(14, 19, 29, 245), gfx.ui(255, 255, 255, 38), 1.0f, true);

  // 1. Top Search Bar (p-3.5 = 14px, pb-2.5 = 10px)
  float ix = mx + 14.0f;
  float iy = my + 14.0f;
  float closeW = 68.0f;
  float inputW = mw - 28.0f - closeW - 12.0f;
  float inputH = 30.0f;

  Gfx::drawFlushRect(vg, ix, iy, inputW, inputH, 8.0f,
                     gfx.ui(0, 0, 0, 115), gfx.ui(56, 189, 248, 89), 1.0f, true);
  drawIcon(vg, IconId::Search, ix + 12.0f, iy + 7.0f, 16.0f, gfx.ui(125, 211, 252, 255));

  char countLbl[96];
  if (count > 0) {
    std::snprintf(countLbl, sizeof(countLbl), "%s · %d/%d cuốn", activeFolderLabel.c_str(), safeIdx + 1, count);
  } else {
    std::snprintf(countLbl, sizeof(countLbl), "%s · 0 cuốn", activeFolderLabel.c_str());
  }
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
  nvgText(vg, ix + inputW - 12.0f, iy + 15.0f, countLbl, nullptr);
  float cb[4];
  nvgTextBounds(vg, 0, 0, countLbl, nullptr, cb);
  float countW = cb[2] - cb[0];

  float textStart = ix + 38.0f;
  float maxQueryW = inputW - 38.0f - countW - 22.0f;
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 14.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
  float cursorX = textStart;
  if (!query.empty()) {
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    std::string qCut = Gfx::truncateEllipsis(vg, query, maxQueryW);
    nvgText(vg, textStart, iy + 15.0f, qCut.c_str(), nullptr);
    float qb[4];
    nvgTextBounds(vg, 0, 0, qCut.c_str(), nullptr, qb);
    cursorX = textStart + (qb[2] - qb[0]) + 2.0f;
  } else {
    nvgFillColor(vg, gfx.ui(100, 116, 139, 255));
    std::string ph = Gfx::truncateEllipsis(vg, "Nhập chữ cái đầu (VD: DMPLK, SNCL) hoặc tên sách...", maxQueryW);
    nvgText(vg, textStart, iy + 15.0f, ph.c_str(), nullptr);
  }
  // Pulsing cursor
  float blink = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(timeSec * 6.0f));
  nvgBeginPath(vg);
  nvgRect(vg, cursorX, iy + 7.0f, 2.0f, 16.0f);
  nvgFillColor(vg, gfx.ui(56, 189, 248, static_cast<uint8_t>(255 * blink)));
  nvgFill(vg);

  // [B] Đóng button
  Gfx::drawFlushRect(vg, ix + inputW + 12.0f, iy, closeW, inputH, 8.0f,
                     gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
  nvgText(vg, ix + inputW + 12.0f + closeW * 0.5f, iy + 15.0f, "[B] Đóng", nullptr);

  nvgBeginPath(vg);
  nvgMoveTo(vg, ix, iy + inputH + 10.0f);
  nvgLineTo(vg, mx + mw - 14.0f, iy + inputH + 10.0f);
  nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);

  // 2. Live Search Matches Strip (h = 92px)
  float stripY = iy + inputH + 18.0f;
  float stripW = mw - 28.0f;
  constexpr float stripH = 92.0f;
  Gfx::drawFlushRect(vg, ix, stripY, stripW, stripH, 8.0f,
                     gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);

  nvgSave(vg);
  nvgScissor(vg, ix + 1.0f, stripY, stripW - 2.0f, stripH);
  if (count == 0) {
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    std::string msg = "Không tìm thấy sách phù hợp với \"" + query + "\"";
    nvgText(vg, ix + stripW * 0.5f, stripY + stripH * 0.5f, msg.c_str(), nullptr);
  } else {
    constexpr float cardW = 205.0f;
    constexpr float gap = 10.0f;
    float totalStripW = 16.0f + count * cardW + std::max(0, count - 1) * gap;
    float maxScroll = std::max(0.0f, totalStripW - stripW);
    float itemLeft = 8.0f + safeIdx * (cardW + gap);
    float itemRight = itemLeft + cardW;
    float targetScroll = searchStripScrollX_;
    if (itemLeft < targetScroll + 8.0f) targetScroll = std::max(0.0f, itemLeft - 8.0f);
    if (itemRight > targetScroll + stripW - 8.0f) targetScroll = std::min(maxScroll, itemRight - stripW + 8.0f);
    searchStripScrollX_ = searchStripScrollX_ + (targetScroll - searchStripScrollX_) * 0.25f;

    float cardH = stripH - 16.0f; // p-2 = 8 top + 8 bottom
    for (int i = 0; i < count; ++i) {
      float cx = ix + 8.0f + i * (cardW + gap) - searchStripScrollX_;
      if (cx + cardW < ix || cx > ix + stripW) continue;
      bool isSel = (i == safeIdx);
      const BookItem& b = *results[i];

      Gfx::drawFlushRect(vg, cx, stripY + 8.0f, cardW, cardH, 8.0f,
                         isSel ? gfx.ui(14, 165, 233, 51) : gfx.ui(0, 0, 0, 89),
                         isSel ? gfx.ui(56, 189, 248, 178) : gfx.ui(255, 255, 255, 26),
                         1.0f, true);

      float coverH = cardH - 12.0f;
      float coverW = coverH * 0.75f;
      drawCoverThumbInNvg(gfx, b, cx + 6.0f, stripY + 14.0f, coverW, coverH, 4.0f);

      float tx = cx + 6.0f + coverW + 10.0f;
      float tw = cardW - (6.0f + coverW + 16.0f);
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
      nvgFontFace(vg, "sans-semi");
      nvgFontSize(vg, 11.0f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
      Gfx::drawTextTruncated(vg, tx, stripY + 15.0f, tw, b.title);

      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 9.5f);
      nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
      Gfx::drawTextTruncated(vg, tx, stripY + 31.0f, tw, b.author);

      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 9.0f);
      nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
      nvgText(vg, tx, stripY + 51.0f, isSel ? "[Start] / Mở để đọc" : formatLabel(b.format), nullptr);
    }
  }
  nvgRestore(vg);

  // 3. Virtual On-Screen Keyboard (4 rows x 10 cols)
  float kbY = stripY + stripH + 12.0f;
  float colGap = 6.0f;
  float rowGap = 6.0f;
  float keyW = (stripW - colGap * 9.0f) / 10.0f;
  float keyH = 32.0f;

  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 10; ++c) {
      std::string kl = KEYBOARD_ROWS[r][c];
      bool isFocused = (r == keyRow && c == keyCol);
      float kx = ix + c * (keyW + colGap);
      float ky = kbY + r * (keyH + rowGap);

      NVGcolor bg = isFocused ? gfx.ui(56, 189, 248, 255)
                    : (kl == "OK") ? gfx.ui(16, 185, 129, 64)
                    : (kl == "CLEAR" || kl == "⌫") ? gfx.ui(244, 63, 94, 46)
                    : gfx.ui(255, 255, 255, 20);
      NVGcolor ring = isFocused ? gfx.ui(56, 189, 248, 255)
                      : (kl == "OK") ? gfx.ui(52, 211, 153, 102)
                      : (kl == "CLEAR" || kl == "⌫") ? gfx.ui(251, 113, 133, 76)
                      : gfx.ui(255, 255, 255, 26);
      NVGcolor txt = isFocused ? gfx.ui(2, 6, 23, 255)
                     : (kl == "OK") ? gfx.ui(167, 243, 208, 255)
                     : (kl == "CLEAR" || kl == "⌫") ? gfx.ui(254, 205, 211, 255)
                     : gfx.ui(226, 232, 240, 255);

      nvgSave(vg);
      if (isFocused) {
        nvgTranslate(vg, kx + keyW * 0.5f, ky + keyH * 0.5f);
        nvgScale(vg, 1.05f, 1.05f);
        nvgTranslate(vg, -(kx + keyW * 0.5f), -(ky + keyH * 0.5f));
        // Glow halo
        Gfx::drawFlushRect(vg, kx - 2.0f, ky - 2.0f, keyW + 4.0f, keyH + 4.0f, 8.0f,
                           gfx.ui(56, 189, 248, 65), nvgRGBA(0, 0, 0, 0), 0.0f);
      }
      Gfx::drawFlushRect(vg, kx, ky, keyW, keyH, 6.0f, bg, ring, isFocused ? 0.0f : 1.0f, true);

      if (kl == "⌫") {
        drawIcon(vg, IconId::Delete, kx + keyW * 0.5f - 7.0f, ky + keyH * 0.5f - 7.0f, 14.0f, txt);
      } else if (kl == "OK") {
        drawIcon(vg, IconId::CornerDownLeft, kx + 11.0f, ky + keyH * 0.5f - 6.0f, 12.0f, txt);
        nvgFontFace(vg, "mono-semi");
        nvgFontSize(vg, 10.0f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, txt);
        nvgText(vg, kx + 26.0f, ky + keyH * 0.5f, "Mở", nullptr);
      } else {
        const char* disp = (kl == "SPACE") ? "Cách" : (kl == "CLEAR") ? "Xóa hết" : kl.c_str();
        nvgFontFace(vg, "mono-semi");
        nvgFontSize(vg, kl.size() > 1 ? 10.0f : 12.0f);
        nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(vg, txt);
        nvgText(vg, kx + keyW * 0.5f, ky + keyH * 0.5f, disp, nullptr);
      }
      nvgRestore(vg);
    }
  }

  // 4. Footer Hints
  float fy = my + mh - 20.0f;
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
  nvgText(vg, ix, fy, "[D-Pad] Phím · [A] Nhập · [X] Xóa · [Y] Xóa hết", nullptr);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
  nvgText(vg, ix + stripW, fy, "[L1/R1] Chọn sách · [Start]/Mở: Đọc · [B] Đóng", nullptr);

  nvgRestore(vg);
  nvgEndFrame(vg);
}

void ModalsRenderer::renderBookInfoModal(Gfx& gfx,
                                         const BookItem& book,
                                         float targetScrollY,
                                         float& outMaxScrollY) {
  NVGcontext* vg = gfx.vg();
  gfx.ensureBookCoverImage(book);

  float popP = Gfx::cubicBezier(modalPopElapsed_, 0.16f, 1.0f, 0.30f, 1.0f);
  float sc = 0.93f + 0.07f * popP;
  float ty = 8.0f * (1.0f - popP);

  glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  nvgBeginPath(vg);
  nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
  nvgFillColor(vg, gfx.ui(0, 0, 0, static_cast<uint8_t>(184 * popP)));
  nvgFill(vg);

  nvgSave(vg);
  nvgGlobalAlpha(vg, popP);
  nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f + ty);
  nvgScale(vg, sc, sc);
  nvgTranslate(vg, -LOGICAL_W * 0.5f, -LOGICAL_H * 0.5f);

  constexpr float mw = 628.0f;
  constexpr float mh = 402.0f;
  float mx = (LOGICAL_W - mw) * 0.5f;
  float my = (LOGICAL_H - mh) * 0.5f;
  Gfx::drawFlushRect(vg, mx, my, mw, mh, 12.0f,
                     gfx.ui(16, 21, 32, 245), gfx.ui(255, 255, 255, 38), 1.0f, true);

  float pad = 16.0f;
  float ix = mx + pad;
  float iy = my + pad;
  float innerW = mw - pad * 2.0f;

  // Header
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
  nvgText(vg, mx + mw - pad, iy + 2.0f, "[▲▼] Cuộn chi tiết", nullptr);

  nvgFontFace(vg, "display");
  nvgFontSize(vg, 16.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
  std::string tCut = Gfx::truncateEllipsis(vg, book.title, innerW - 155.0f);
  nvgText(vg, ix, iy, tCut.c_str(), nullptr);
  float tb[4];
  nvgTextBounds(vg, 0, 0, tCut.c_str(), nullptr, tb);
  float badgeX = ix + (tb[2] - tb[0]) + 8.0f;
  Gfx::drawFlushRect(vg, badgeX, iy + 1.0f, 36.0f, 18.0f, 4.0f,
                     gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
  nvgFontFace(vg, "mono-semi");
  nvgFontSize(vg, 9.5f);
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(186, 230, 253, 255));
  nvgText(vg, badgeX + 18.0f, iy + 10.0f, formatLabel(book.format), nullptr);

  nvgFontFace(vg, "sans");
  nvgFontSize(vg, 12.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
  Gfx::drawTextTruncated(vg, ix, iy + 22.0f, innerW - 105.0f, book.author + " · " + book.folderName);

  float divTop = iy + 46.0f;
  nvgBeginPath(vg);
  nvgMoveTo(vg, ix, divTop);
  nvgLineTo(vg, mx + mw - pad, divTop);
  nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);

  float bodyTop = divTop + 12.0f;
  float footerTop = my + mh - 48.0f;
  float bodyH = footerTop - bodyTop - 10.0f;

  // Left Cover (w=112px) & Progress Card
  constexpr float leftW = 112.0f;
  constexpr float covH = 149.33f;
  drawCoverThumbInNvg(gfx, book, ix, bodyTop, leftW, covH, 8.0f);

  int pct = static_cast<int>(std::round((static_cast<float>(book.currentPage + 1) /
                                         std::max(1, book.totalPages)) *
                                        100.0f));
  float progY = bodyTop + covH + 10.0f;
  Gfx::drawFlushRect(vg, ix, progY, leftW, 54.0f, 8.0f,
                     gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
  nvgText(vg, ix + 8.0f, progY + 6.0f, "Tiến độ", nullptr);
  nvgFontFace(vg, "mono-semi");
  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
  char pctBuf[16];
  std::snprintf(pctBuf, sizeof(pctBuf), "%d%%", pct);
  nvgText(vg, ix + leftW - 8.0f, progY + 6.0f, pctBuf, nullptr);

  // Gradient bar
  float barW = leftW - 16.0f;
  nvgBeginPath(vg);
  nvgRoundedRect(vg, ix + 8.0f, progY + 23.0f, barW, 6.0f, 3.0f);
  nvgFillColor(vg, gfx.ui(255, 255, 255, 26));
  nvgFill(vg);
  float fillW = barW * (std::max(4, pct) / 100.0f);
  NVGpaint pgGrad = nvgLinearGradient(vg, ix + 8.0f, 0, ix + 8.0f + fillW, 0,
                                      gfx.ui(56, 189, 248, 255), gfx.ui(52, 211, 153, 255));
  nvgBeginPath(vg);
  nvgRoundedRect(vg, ix + 8.0f, progY + 23.0f, fillW, 6.0f, 3.0f);
  nvgFillPaint(vg, pgGrad);
  nvgFill(vg);

  char pgTxt[40];
  std::snprintf(pgTxt, sizeof(pgTxt), "%d/%d trang", book.currentPage + 1, book.totalPages);
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 9.5f);
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
  nvgText(vg, ix + leftW * 0.5f, progY + 35.0f, pgTxt, nullptr);

  // Right Scrollable Info
  float rightX = ix + leftW + 16.0f;
  float rightW = innerW - leftW - 16.0f - 12.0f; // pr-3 for scrollbar

  std::string fileName, dirPath;
  BookStore::splitFileLocation(book.filePath, fileName, dirPath);
  int curChapIdx = 0, totChaps = 1;
  std::string chapTitle;
  BookStore::getCurrentChapterInfo(book, curChapIdx, totChaps, chapTitle);
  int totalChapsDisp = std::max(totChaps, std::max(1, book.chapterCount));
  int64_t charCount = 0, wordCount = 0;
  BookStore::getBookTextStats(book, charCount, wordCount);

  struct InfoRow {
    std::string label;
    std::string value;
    NVGcolor accent;
    bool mono;
  };
  std::vector<InfoRow> infoRows = {
    {"Tên tập tin", fileName, gfx.ui(241, 245, 249, 255), true},
    {"Vị trí", dirPath, gfx.ui(241, 245, 249, 255), true},
    {"Kích cỡ", BookStore::formatFileSizeVi(book.fileSize), gfx.ui(186, 230, 253, 255), true},
    {"Định dạng", formatLabel(book.format), gfx.ui(167, 243, 208, 255), true},
    {"Số trang", std::to_string(book.totalPages), gfx.ui(241, 245, 249, 255), true},
    {"Trang hiện tại", std::to_string(book.currentPage + 1) + " (" + std::to_string(pct) + "%)", gfx.ui(125, 211, 252, 255), true},
    {"Số chương", std::to_string(totalChapsDisp), gfx.ui(241, 245, 249, 255), true},
    {"Chương hiện tại", std::to_string(curChapIdx + 1) + ", " + chapTitle, gfx.ui(241, 245, 249, 255), false},
    {"Đánh dấu trang", book.bookmarks.empty() ? "Chưa có" : (std::to_string(book.bookmarks.size()) + " trang"),
     book.bookmarks.empty() ? gfx.ui(241, 245, 249, 255) : gfx.ui(253, 164, 175, 255), false},
  };

  std::vector<InfoRow> readingRows = {
    {"Thời gian đã đọc", BookStore::formatReadingTimeVi(book.readingSeconds),
     book.readingSeconds > 0 ? gfx.ui(253, 230, 138, 255) : gfx.ui(241, 245, 249, 255), true},
    {"Ước tính còn lại", BookStore::estimateRemainingTimeVi(book), gfx.ui(167, 243, 208, 255), true},
  };
  if (book.format != BookFormat::CBZ && charCount > 0) {
    readingRows.push_back({"Ký tự trong sách", formatNumberVi(charCount), gfx.ui(241, 245, 249, 255), true});
    readingRows.push_back({"Từ trong sách", formatNumberVi(wordCount), gfx.ui(241, 245, 249, 255), true});
  }

  std::vector<InfoRow> pdfRows;
  if (book.format == BookFormat::PDF) {
    pdfRows = {
      {"Creator",  book.pdfMeta.creator.empty()  ? "—" : book.pdfMeta.creator,  gfx.ui(226, 232, 240, 255), true},
      {"Subject",  book.pdfMeta.subject.empty()  ? "—" : book.pdfMeta.subject,  gfx.ui(226, 232, 240, 255), true},
      {"Keywords", book.pdfMeta.keywords.empty() ? "—" : book.pdfMeta.keywords, gfx.ui(226, 232, 240, 255), true},
      {"Producer", book.pdfMeta.producer.empty() ? "—" : book.pdfMeta.producer, gfx.ui(226, 232, 240, 255), true},
      {"Version",  book.pdfMeta.version.empty()  ? "PDF-1.x" : book.pdfMeta.version, gfx.ui(226, 232, 240, 255), true},
    };
  }

  // First pass: measure total content height to clamp scroll accurately
  nvgFontFace(vg, "sans");
  nvgFontSize(vg, 11.0f);
  std::vector<std::string> synLines;
  if (!book.synopsis.empty()) {
    synLines = Gfx::wrapTextLines(vg, book.synopsis, rightW - 24.0f);
  }
  float synH = synLines.empty() ? 0.0f : (16.0f + synLines.size() * 17.0f + 10.0f);
  float infoBoxH = 34.0f + infoRows.size() * 21.0f;
  float readBoxH = 34.0f + readingRows.size() * 21.0f;
  float pdfBoxH = pdfRows.empty() ? 0.0f : (34.0f + pdfRows.size() * 21.0f + 10.0f);
  float totalContentH = synH + infoBoxH + 10.0f + readBoxH + (pdfBoxH > 0 ? pdfBoxH : 0.0f);
  outMaxScrollY = std::max(0.0f, totalContentH - bodyH);
  float clampedTarget = std::clamp(targetScrollY, 0.0f, outMaxScrollY);
  infoScrollY_ = infoScrollY_ + (clampedTarget - infoScrollY_) * 0.25f;

  nvgSave(vg);
  nvgScissor(vg, rightX, bodyTop, rightW, bodyH);
  float curY = bodyTop - infoScrollY_;

  if (!synLines.empty()) {
    float boxH = 16.0f + synLines.size() * 17.0f;
    Gfx::drawFlushRect(vg, rightX, curY, rightW, boxH, 8.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 11.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    for (size_t i = 0; i < synLines.size(); ++i) {
      nvgText(vg, rightX + 12.0f, curY + 8.0f + i * 17.0f, synLines[i].c_str(), nullptr);
    }
    curY += boxH + 10.0f;
  }

  auto drawSectionBox = [&](const char* title, IconId ic, bool hasIcon, NVGcolor headCol, const std::vector<InfoRow>& rows) {
    float bh = 34.0f + rows.size() * 21.0f;
    Gfx::drawFlushRect(vg, rightX, curY, rightW, bh, 8.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    float tx = rightX + 12.0f;
    if (hasIcon) {
      drawIcon(vg, ic, tx, curY + 9.0f, 12.0f, headCol);
      tx += 18.0f;
    }
    nvgFontFace(vg, "sans-semi");
    nvgFontSize(vg, 10.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, headCol);
    nvgText(vg, tx, curY + 9.0f, title, nullptr);

    float ry = curY + 28.0f;
    for (size_t i = 0; i < rows.size(); ++i) {
      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
      nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
      std::string lblStr = rows[i].label + ":";
      nvgText(vg, rightX + 12.0f, ry, lblStr.c_str(), nullptr);
      float lb[4];
      nvgTextBounds(vg, 0, 0, lblStr.c_str(), nullptr, lb);

      float maxValW = rightW - 24.0f - (lb[2] - lb[0]) - 12.0f;
      nvgFontFace(vg, rows[i].mono ? "mono" : "sans");
      nvgFontSize(vg, rows[i].mono ? 10.5f : 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
      nvgFillColor(vg, rows[i].accent);
      std::string valCut = Gfx::truncateEllipsis(vg, rows[i].value, std::max(40.0f, maxValW));
      nvgText(vg, rightX + rightW - 12.0f, ry, valCut.c_str(), nullptr);

      if (i + 1 < rows.size()) {
        nvgBeginPath(vg);
        nvgMoveTo(vg, rightX + 12.0f, ry + 18.0f);
        nvgLineTo(vg, rightX + rightW - 12.0f, ry + 18.0f);
        nvgStrokeColor(vg, gfx.ui(255, 255, 255, 13));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);
      }
      ry += 21.0f;
    }
    curY += bh + 10.0f;
  };

  drawSectionBox("THÔNG TIN TẬP TIN & VỊ TRÍ", IconId::FileText, true, gfx.ui(125, 211, 252, 255), infoRows);
  drawSectionBox("THỐNG KÊ ĐỌC SÁCH", IconId::Clock, true, gfx.ui(252, 211, 77, 255), readingRows);
  if (!pdfRows.empty()) {
    drawSectionBox("SIÊU DỮ LIỆU PDF", IconId::FileText, false, gfx.ui(110, 231, 183, 255), pdfRows);
  }
  nvgRestore(vg);

  // Thin scrollbar indicator
  if (outMaxScrollY > 2.0f) {
    float trackX = rightX + rightW + 6.0f;
    float trackY = bodyTop + 4.0f;
    float trackH = bodyH - 8.0f;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, trackX, trackY, 2.5f, trackH, 1.25f);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 20));
    nvgFill(vg);

    float thumbRatio = std::max(0.18f, bodyH / totalContentH);
    float thumbH = trackH * thumbRatio;
    float thumbY = trackY + (infoScrollY_ / outMaxScrollY) * (trackH - thumbH);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, trackX, thumbY, 2.5f, thumbH, 1.25f);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 89));
    nvgFill(vg);
  }

  // Footer Actions
  nvgBeginPath(vg);
  nvgMoveTo(vg, ix, footerTop);
  nvgLineTo(vg, mx + mw - pad, footerTop);
  nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);

  float fy = footerTop + 10.0f;
  // [Y] Favorite
  const char* favLbl = book.favorite ? "[Y] Đã thích" : "[Y] Yêu thích";
  float favW = book.favorite ? 104.0f : 106.0f;
  Gfx::drawFlushRect(vg, ix, fy, favW, 28.0f, 8.0f,
                     book.favorite ? gfx.ui(251, 191, 36, 51) : gfx.ui(255, 255, 255, 20),
                     book.favorite ? gfx.ui(251, 191, 36, 115) : nvgRGBA(0, 0, 0, 0),
                     book.favorite ? 1.0f : 0.0f, true);
  drawIcon(vg, book.favorite ? IconId::StarFilled : IconId::Star, ix + 10.0f, fy + 7.0f, 14.0f,
           book.favorite ? gfx.ui(252, 211, 77, 255) : gfx.ui(203, 213, 225, 255));
  nvgFontFace(vg, "sans-medium");
  nvgFontSize(vg, 12.0f);
  nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, book.favorite ? gfx.ui(253, 230, 138, 255) : gfx.ui(203, 213, 225, 255));
  nvgText(vg, ix + 29.0f, fy + 14.0f, favLbl, nullptr);

  // Right actions
  float rx = mx + mw - pad;
  const char* readLbl = book.currentPage > 0 ? "[A] Đọc tiếp" : "[A] Đọc";
  float readW = book.currentPage > 0 ? 112.0f : 86.0f;
  rx -= readW;
  Gfx::drawFlushRect(vg, rx, fy, readW, 28.0f, 8.0f,
                     gfx.ui(14, 165, 233, 255), nvgRGBA(0, 0, 0, 0), 0.0f);
  drawIcon(vg, IconId::BookOpen, rx + 12.0f, fy + 7.0f, 14.0f, gfx.ui(2, 6, 23, 255));
  nvgFontFace(vg, "sans-semi");
  nvgFillColor(vg, gfx.ui(2, 6, 23, 255));
  nvgText(vg, rx + 31.0f, fy + 14.0f, readLbl, nullptr);
  rx -= 6.0f;

  if (book.currentPage > 0) {
    float rstW = 114.0f;
    rx -= rstW;
    Gfx::drawFlushRect(vg, rx, fy, rstW, 28.0f, 8.0f,
                       gfx.ui(245, 158, 11, 46), gfx.ui(251, 191, 36, 102), 1.0f, true);
    drawIcon(vg, IconId::RotateCcw, rx + 10.0f, fy + 7.0f, 14.0f, gfx.ui(253, 230, 138, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFillColor(vg, gfx.ui(253, 230, 138, 255));
    nvgText(vg, rx + 28.0f, fy + 14.0f, "[R1] Đọc từ đầu", nullptr);
    rx -= 6.0f;
  }

  float clsW = 74.0f;
  rx -= clsW;
  Gfx::drawFlushRect(vg, rx, fy, clsW, 28.0f, 8.0f,
                     gfx.ui(255, 255, 255, 20), nvgRGBA(0, 0, 0, 0), 0.0f);
  nvgFontFace(vg, "sans-medium");
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
  nvgText(vg, rx + clsW * 0.5f, fy + 14.0f, "[B] Đóng", nullptr);

  nvgRestore(vg);
  nvgEndFrame(vg);
}

void ModalsRenderer::renderSettingsModal(Gfx& gfx,
                                         const AppSettings& settings,
                                         LibraryViewMode viewMode,
                                         SettingsTab activeTab,
                                         GuideSubTab guideSubTab,
                                         int activeRow,
                                         bool isRescanning,
                                         const std::string& rescanStatus,
                                         float copyTargetScrollY,
                                         float& outCopyMaxScrollY,
                                         float timeSec) {
  NVGcontext* vg = gfx.vg();
  float targetBodyH = (activeTab == SettingsTab::General) ? 338.0f
                      : (activeTab == SettingsTab::About) ? 248.0f
                      : (guideSubTab == GuideSubTab::Keys) ? 248.0f
                                                           : 304.0f;
  settingsTargetBodyH_ = targetBodyH;
  settingsBodyH_ = smoothDecay(settingsBodyH_, targetBodyH, 14.0f, lastDt_);
  if (std::fabs(settingsBodyH_ - targetBodyH) < 0.25f) {
    settingsBodyH_ = targetBodyH;
  }

  float popP = Gfx::cubicBezier(modalPopElapsed_, 0.16f, 1.0f, 0.30f, 1.0f);
  float sc = 0.93f + 0.07f * popP;
  float ty = 8.0f * (1.0f - popP);

  glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  nvgBeginPath(vg);
  nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
  nvgFillColor(vg, gfx.ui(0, 0, 0, static_cast<uint8_t>(173 * popP)));
  nvgFill(vg);

  nvgSave(vg);
  nvgGlobalAlpha(vg, popP);
  nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f + ty);
  nvgScale(vg, sc, sc);
  nvgTranslate(vg, -LOGICAL_W * 0.5f, -LOGICAL_H * 0.5f);

  constexpr float mw = 640.0f;
  float mh = 16.0f + 40.0f + settingsBodyH_ + 16.0f;
  float mx = (LOGICAL_W - mw) * 0.5f;
  float my = (LOGICAL_H - mh) * 0.5f;
  Gfx::drawFlushRect(vg, mx, my, mw, mh, 12.0f,
                     gfx.ui(15, 20, 30, 245), gfx.ui(255, 255, 255, 38), 1.0f, true);

  float ix = mx + 16.0f;
  float iy = my + 16.0f;
  float innerW = mw - 32.0f;

  // Tabs Header
  auto drawHeaderTab = [&](float tx, const char* lbl, IconId ic, bool act,
                           NVGcolor fill, NVGcolor ring, NVGcolor txtCol) -> float {
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.5f);
    float b[4];
    nvgTextBounds(vg, 0, 0, lbl, nullptr, b);
    float tw = 20.0f + 14.0f + 6.0f + (b[2] - b[0]);
    Gfx::drawFlushRect(vg, tx, iy, tw, 28.0f, 8.0f,
                       act ? fill : nvgRGBA(0, 0, 0, 0),
                       act ? ring : nvgRGBA(0, 0, 0, 0),
                       act ? 1.0f : 0.0f, true);
    drawIcon(vg, ic, tx + 10.0f, iy + 7.0f, 14.0f, act ? txtCol : gfx.ui(148, 163, 184, 255));
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, act ? txtCol : gfx.ui(148, 163, 184, 255));
    nvgText(vg, tx + 29.0f, iy + 14.0f, lbl, nullptr);
    return tx + tw + 6.0f;
  };

  float tabX = ix;
  tabX = drawHeaderTab(tabX, "Cài đặt", IconId::Settings, activeTab == SettingsTab::General,
                       gfx.ui(14, 165, 233, 51), gfx.ui(56, 189, 248, 128), gfx.ui(186, 230, 253, 255));
  tabX = drawHeaderTab(tabX, "Hướng dẫn", IconId::BookOpen, activeTab == SettingsTab::Controls,
                       gfx.ui(245, 158, 11, 51), gfx.ui(251, 191, 36, 128), gfx.ui(253, 230, 138, 255));
  drawHeaderTab(tabX, "About", IconId::Info, activeTab == SettingsTab::About,
                gfx.ui(16, 185, 129, 51), gfx.ui(52, 211, 153, 128), gfx.ui(167, 243, 208, 255));

  // Right header: [L1/R1] Đổi tab  [B] Đóng
  Gfx::drawFlushRect(vg, ix + innerW - 64.0f, iy + 2.0f, 64.0f, 24.0f, 4.0f,
                     gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
  nvgFontFace(vg, "mono");
  nvgFontSize(vg, 10.0f);
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
  nvgText(vg, ix + innerW - 32.0f, iy + 14.0f, "[B] Đóng", nullptr);

  nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
  nvgText(vg, ix + innerW - 72.0f, iy + 14.0f, "[L1/R1] Đổi tab", nullptr);

  nvgBeginPath(vg);
  nvgMoveTo(vg, ix, iy + 38.0f);
  nvgLineTo(vg, ix + innerW, iy + 38.0f);
  nvgStrokeColor(vg, gfx.ui(255, 255, 255, 26));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);

  float bodyY = iy + 48.0f;
  nvgSave(vg);
  nvgScissor(vg, ix - 2.0f, bodyY - 2.0f, innerW + 4.0f, settingsBodyH_ + 4.0f);

  if (activeTab == SettingsTab::General) {
    float ry = bodyY;
    auto drawRowBox = [&](int idx, float h) {
      bool act = (activeRow == idx);
      Gfx::drawFlushRect(vg, ix, ry, innerW, h, 8.0f,
                         act ? gfx.ui(14, 165, 233, 46) : gfx.ui(255, 255, 255, 10),
                         act ? gfx.ui(56, 189, 248, 140) : nvgRGBA(0, 0, 0, 0),
                         act ? 1.0f : 0.0f, true);
    };

    // Row 0: SFX Enable (h=39)
    drawRowBox(0, 39.0f);
    drawIcon(vg, settings.sfxEnabled ? IconId::Volume2 : IconId::VolumeX, ix + 12.0f, ry + 11.5f, 16.0f,
             settings.sfxEnabled ? gfx.ui(125, 211, 252, 255) : gfx.ui(100, 116, 139, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 6.0f, "Âm thanh hiệu ứng (SFX)", nullptr);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + 36.0f, ry + 21.5f, "Tiếng chọn sách, lật trang, gập sách, đánh dấu", nullptr);
    Gfx::drawFlushRect(vg, ix + innerW - 86.0f, ry + 7.0f, 74.0f, 25.0f, 6.0f,
                       settings.sfxEnabled ? gfx.ui(16, 185, 129, 64) : gfx.ui(255, 255, 255, 26),
                       settings.sfxEnabled ? gfx.ui(52, 211, 153, 102) : nvgRGBA(0, 0, 0, 0),
                       settings.sfxEnabled ? 1.0f : 0.0f, true);
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.5f);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, settings.sfxEnabled ? gfx.ui(167, 243, 208, 255) : gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + innerW - 49.0f, ry + 19.5f, settings.sfxEnabled ? "Đang bật" : "Đã tắt", nullptr);
    ry += 43.0f;

    constexpr float kSliderValueColW = 76.0f;
    constexpr float kSliderW = 148.0f;
    const float kSliderBarRight = ix + innerW - 12.0f - kSliderValueColW;
    const float kSliderBarX = kSliderBarRight - kSliderW;

    // Row 1: SFX Volume (h=31)
    drawRowBox(1, 31.0f);
    drawIcon(vg, IconId::Volume1, ix + 12.0f, ry + 7.5f, 16.0f, gfx.ui(125, 211, 252, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Âm lượng hiệu ứng", nullptr);
    {
      int pct = static_cast<int>(std::round(settings.sfxVolume * 100.0f));
      char vStr[16];
      std::snprintf(vStr, sizeof(vStr), "%d%%", pct);
      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
      nvgText(vg, ix + innerW - 12.0f, ry + 15.5f, vStr, nullptr);

      nvgBeginPath(vg);
      nvgRoundedRect(vg, kSliderBarX, ry + 13.0f, kSliderW, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 38));
      nvgFill(vg);
      if (settings.sfxVolume > 0.005f) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, kSliderBarX, ry + 13.0f, kSliderW * settings.sfxVolume, 5.0f, 2.5f);
        nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
        nvgFill(vg);
      }
      nvgBeginPath(vg);
      nvgCircle(vg, kSliderBarX + kSliderW * settings.sfxVolume, ry + 15.5f, 5.5f);
      nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
      nvgFill(vg);
    }
    ry += 35.0f;

    // Row 2: Library View Mode (h=31)
    drawRowBox(2, 31.0f);
    drawIcon(vg, IconId::LayoutGrid, ix + 12.0f, ry + 7.5f, 16.0f, gfx.ui(165, 180, 252, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Kiểu giao diện Thư viện", nullptr);
    {
      const char* lbl = getViewModes()[static_cast<int>(viewMode)].label;
      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 11.5f);
      float tb[4];
      nvgTextBounds(vg, 0, 0, lbl, nullptr, tb);
      float boxW = std::clamp((tb[2] - tb[0]) + 24.0f, 118.0f, kSliderBarRight - kSliderBarX + kSliderValueColW);
      float boxX = ix + innerW - 12.0f - boxW;
      Gfx::drawFlushRect(vg, boxX, ry + 4.0f, boxW, 23.0f, 4.0f,
                         gfx.ui(30, 41, 59, 255), gfx.ui(255, 255, 255, 38), 1.0f, true);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(186, 230, 253, 255));
      nvgText(vg, boxX + boxW * 0.5f, ry + 15.5f, lbl, nullptr);
    }
    ry += 35.0f;

    // Row 3: Sort Order (h=31)
    drawRowBox(3, 31.0f);
    drawIcon(vg, IconId::ArrowUpDown, ix + 12.0f, ry + 7.5f, 16.0f, gfx.ui(110, 231, 183, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Sắp xếp sách trong thư mục", nullptr);
    {
      const char* lbl = getSortModes()[static_cast<int>(settings.sortBy)].label;
      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 11.5f);
      float tb[4];
      nvgTextBounds(vg, 0, 0, lbl, nullptr, tb);
      float boxW = std::clamp((tb[2] - tb[0]) + 24.0f, 136.0f, 236.0f);
      float boxX = ix + innerW - 12.0f - boxW;
      Gfx::drawFlushRect(vg, boxX, ry + 4.0f, boxW, 23.0f, 4.0f,
                         gfx.ui(30, 41, 59, 255), gfx.ui(255, 255, 255, 38), 1.0f, true);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(167, 243, 208, 255));
      std::string cut = Gfx::truncateEllipsis(vg, lbl, boxW - 18.0f);
      nvgText(vg, boxX + boxW * 0.5f, ry + 15.5f, cut.c_str(), nullptr);
    }
    ry += 35.0f;

    // Row 4: Library Background Color Source (h=31)
    drawRowBox(4, 31.0f);
    drawIcon(vg, IconId::Palette, ix + 12.0f, ry + 7.5f, 16.0f, gfx.ui(196, 181, 253, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Màu nền Thư viện", nullptr);
    {
      const char* lbl = settings.libraryCoverAmbient ? "Theo bìa sách" : "Mặc định";
      nvgFontFace(vg, "sans-medium");
      nvgFontSize(vg, 11.5f);
      float tb[4];
      nvgTextBounds(vg, 0, 0, lbl, nullptr, tb);
      float boxW = std::clamp((tb[2] - tb[0]) + 24.0f, 108.0f, 160.0f);
      float boxX = ix + innerW - 12.0f - boxW;
      Gfx::drawFlushRect(vg, boxX, ry + 4.0f, boxW, 23.0f, 6.0f,
                         settings.libraryCoverAmbient ? gfx.ui(139, 92, 246, 56) : gfx.ui(30, 41, 59, 255),
                         settings.libraryCoverAmbient ? gfx.ui(167, 139, 250, 128) : gfx.ui(255, 255, 255, 38),
                         1.0f, true);
      nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, settings.libraryCoverAmbient ? gfx.ui(221, 214, 254, 255) : gfx.ui(203, 213, 225, 255));
      nvgText(vg, boxX + boxW * 0.5f, ry + 15.5f, lbl, nullptr);
    }
    ry += 35.0f;

    // Row 5: UI Brightness (h=31) — affects all UI chrome, never book covers
    drawRowBox(5, 31.0f);
    drawIcon(vg, IconId::Sun, ix + 12.0f, ry + 7.5f, 16.0f, gfx.ui(125, 211, 252, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Độ sáng giao diện", nullptr);
    {
      int uiBr = std::clamp(settings.uiBrightness, 60, 160);
      float tBr = static_cast<float>(uiBr - 60) / 100.0f;
      char bStr[16];
      std::snprintf(bStr, sizeof(bStr), "%d%%", uiBr);
      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, gfx.ui(125, 211, 252, 255));
      nvgText(vg, ix + innerW - 12.0f, ry + 15.5f, bStr, nullptr);

      nvgBeginPath(vg);
      nvgRoundedRect(vg, kSliderBarX, ry + 13.0f, kSliderW, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 38));
      nvgFill(vg);
      if (tBr > 0.005f) {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, kSliderBarX, ry + 13.0f, std::max(4.0f, kSliderW * tBr), 5.0f, 2.5f);
        nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
        nvgFill(vg);
      }
      nvgBeginPath(vg);
      nvgCircle(vg, kSliderBarX + kSliderW * tBr, ry + 15.5f, 5.5f);
      nvgFillColor(vg, gfx.ui(56, 189, 248, 255));
      nvgFill(vg);
    }
    ry += 35.0f;

    // Row 6: UI Color Tone (h=31) — -50 (cool) .. 0 (neutral) .. +50 (warm)
    drawRowBox(6, 31.0f);
    drawIcon(vg, IconId::Sunset, ix + 12.0f, ry + 7.5f, 16.0f, gfx.ui(252, 211, 77, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Tông màu giao diện", nullptr);
    {
      int tone = std::clamp(settings.uiTone, -50, 50);
      float tTone = static_cast<float>(tone + 50) / 100.0f;
      char tStr[28];
      if (tone > 0) std::snprintf(tStr, sizeof(tStr), "Ấm +%d", tone);
      else if (tone < 0) std::snprintf(tStr, sizeof(tStr), "Lạnh %d", tone);
      else std::snprintf(tStr, sizeof(tStr), "Trung tính");
      NVGcolor toneCol = tone > 0 ? gfx.ui(252, 211, 77, 255)
                         : tone < 0 ? gfx.ui(125, 211, 252, 255)
                                    : gfx.ui(203, 213, 225, 255);
      nvgFontFace(vg, "mono");
      nvgFontSize(vg, 11.0f);
      nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
      nvgFillColor(vg, toneCol);
      nvgText(vg, ix + innerW - 12.0f, ry + 15.5f, tStr, nullptr);

      float midX = kSliderBarX + kSliderW * 0.5f;
      float knobX = kSliderBarX + kSliderW * tTone;
      nvgBeginPath(vg);
      nvgRoundedRect(vg, kSliderBarX, ry + 13.0f, kSliderW, 5.0f, 2.5f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 38));
      nvgFill(vg);
      if (tone != 0) {
        float fx = std::min(midX, knobX);
        float fw = std::max(3.0f, std::fabs(knobX - midX));
        nvgBeginPath(vg);
        nvgRoundedRect(vg, fx, ry + 13.0f, fw, 5.0f, 2.5f);
        nvgFillColor(vg, tone > 0 ? gfx.ui(251, 191, 36, 255) : gfx.ui(56, 189, 248, 255));
        nvgFill(vg);
      }
      nvgBeginPath(vg);
      nvgRect(vg, midX - 0.5f, ry + 10.5f, 1.0f, 10.0f);
      nvgFillColor(vg, gfx.ui(255, 255, 255, 96));
      nvgFill(vg);
      nvgBeginPath(vg);
      nvgCircle(vg, knobX, ry + 15.5f, 5.5f);
      nvgFillColor(vg, tone == 0 ? gfx.ui(226, 232, 240, 255) : toneCol);
      nvgFill(vg);
    }
    ry += 35.0f;

    // Row 7: Show Hints (h=31)
    drawRowBox(7, 31.0f);
    drawIcon(vg, settings.showHints ? IconId::Eye : IconId::EyeOff, ix + 12.0f, ry + 7.5f, 16.0f,
             settings.showHints ? gfx.ui(103, 232, 249, 255) : gfx.ui(100, 116, 139, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 15.5f, "Hiển thị thanh Gợi ý phím", nullptr);
    Gfx::drawFlushRect(vg, ix + innerW - 86.0f, ry + 4.0f, 74.0f, 23.0f, 6.0f,
                       settings.showHints ? gfx.ui(16, 185, 129, 64) : gfx.ui(255, 255, 255, 26),
                       settings.showHints ? gfx.ui(52, 211, 153, 102) : nvgRGBA(0, 0, 0, 0),
                       settings.showHints ? 1.0f : 0.0f, true);
    nvgFontSize(vg, 11.5f);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, settings.showHints ? gfx.ui(167, 243, 208, 255) : gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + innerW - 49.0f, ry + 15.5f, settings.showHints ? "Hiển thị" : "Ẩn", nullptr);
    ry += 35.0f;

    // Row 8: Rescan Books (h=40)
    drawRowBox(8, 40.0f);
    drawIcon(vg, IconId::FolderSync, ix + 12.0f, ry + 12.0f, 16.0f, gfx.ui(252, 211, 77, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 12.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 36.0f, ry + 6.0f, "Quét lại thư mục Books", nullptr);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    std::string subMsg = rescanStatus.empty() ? "Cập nhật cache tại ports/cozyread/data/cache.json" : rescanStatus;
    Gfx::drawTextTruncated(vg, ix + 36.0f, ry + 21.5f, innerW - 156.0f, subMsg);

    float rBtnW = 104.0f;
    float rBtnX = ix + innerW - 12.0f - rBtnW;
    Gfx::drawFlushRect(vg, rBtnX, ry + 7.5f, rBtnW, 25.0f, 6.0f,
                       gfx.ui(245, 158, 11, 51), gfx.ui(251, 191, 36, 102), 1.0f, true);
    if (isRescanning) {
      nvgSave(vg);
      nvgTranslate(vg, rBtnX + 16.0f, ry + 20.0f);
      nvgRotate(vg, timeSec * 6.0f);
      drawIcon(vg, IconId::RefreshCw, -6.0f, -6.0f, 12.0f, gfx.ui(253, 230, 138, 255));
      nvgRestore(vg);
    } else {
      drawIcon(vg, IconId::RefreshCw, rBtnX + 10.0f, ry + 14.0f, 12.0f, gfx.ui(253, 230, 138, 255));
    }
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.5f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(253, 230, 138, 255));
    nvgText(vg, rBtnX + 27.0f, ry + 20.0f, isRescanning ? "Đang quét..." : "[A] Quét lại", nullptr);

  } else if (activeTab == SettingsTab::Controls) {
    // Sub-tab bar
    bool isKeys = (guideSubTab == GuideSubTab::Keys);
    Gfx::drawFlushRect(vg, ix, bodyY, 262.0f, 28.0f, 8.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    Gfx::drawFlushRect(vg, ix + 2.0f, bodyY + 2.0f, 118.0f, 24.0f, 6.0f,
                       isKeys ? gfx.ui(14, 165, 233, 56) : nvgRGBA(0, 0, 0, 0),
                       isKeys ? gfx.ui(56, 189, 248, 115) : nvgRGBA(0, 0, 0, 0),
                       isKeys ? 1.0f : 0.0f, true);
    drawIcon(vg, IconId::Gamepad2, ix + 10.0f, bodyY + 8.0f, 12.0f,
             isKeys ? gfx.ui(186, 230, 253, 255) : gfx.ui(148, 163, 184, 255));
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 10.5f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, isKeys ? gfx.ui(186, 230, 253, 255) : gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + 27.0f, bodyY + 14.0f, "Hướng dẫn phím", nullptr);

    Gfx::drawFlushRect(vg, ix + 124.0f, bodyY + 2.0f, 136.0f, 24.0f, 6.0f,
                       !isKeys ? gfx.ui(245, 158, 11, 56) : nvgRGBA(0, 0, 0, 0),
                       !isKeys ? gfx.ui(251, 191, 36, 115) : nvgRGBA(0, 0, 0, 0),
                       !isKeys ? 1.0f : 0.0f, true);
    drawIcon(vg, IconId::FolderOpen, ix + 132.0f, bodyY + 8.0f, 12.0f,
             !isKeys ? gfx.ui(253, 230, 138, 255) : gfx.ui(148, 163, 184, 255));
    nvgFillColor(vg, !isKeys ? gfx.ui(253, 230, 138, 255) : gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + 149.0f, bodyY + 14.0f, "Hướng dẫn copy sách", nullptr);

    nvgFontFace(vg, "mono");
    nvgFontSize(vg, 9.5f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + innerW, bodyY + 14.0f, isKeys ? "[◀▶] Đổi mục" : "[◀▶] Đổi mục · [▲▼] Cuộn", nullptr);

    float cY = bodyY + 38.0f;
    if (isKeys) {
      float colW = (innerW - 12.0f) * 0.5f;
      float colH = 208.0f;
      auto drawCol = [&](float cx, const char* title, NVGcolor tCol,
                         const std::pair<const char*, const char*>* rows, int rowCnt) {
        Gfx::drawFlushRect(vg, cx, cY, colW, colH, 8.0f,
                           gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
        nvgFontFace(vg, "sans-semi");
        nvgFontSize(vg, 10.0f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
        nvgFillColor(vg, tCol);
        nvgText(vg, cx + 10.0f, cY + 10.0f, title, nullptr);

        float ry2 = cY + 28.0f;
        for (int i = 0; i < rowCnt; ++i) {
          nvgFontFace(vg, "mono");
          nvgFontSize(vg, 9.0f);
          nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
          nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
          nvgText(vg, cx + 10.0f, ry2, rows[i].first, nullptr);

          float kb[4];
          nvgTextBounds(vg, 0, 0, rows[i].first, nullptr, kb);
          float availDescW = std::max(40.0f, colW - 20.0f - (kb[2] - kb[0]) - 10.0f);

          nvgFontFace(vg, "sans");
          nvgFontSize(vg, 9.0f);
          nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
          nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
          std::string desc = Gfx::truncateEllipsis(vg, rows[i].second, availDescW);
          nvgText(vg, cx + colW - 10.0f, ry2, desc.c_str(), nullptr);
          ry2 += 19.5f;
        }
      };
      drawCol(ix, "Tại Thư viện sách", gfx.ui(125, 211, 252, 255), CONTROL_ROWS_LIBRARY, 8);
      drawCol(ix + colW + 12.0f, "Khi đang đọc sách", gfx.ui(252, 211, 77, 255), CONTROL_ROWS_READER, 9);
      outCopyMaxScrollY = 0.0f;
    } else {
      // Scrollable Copy Guide (max-h 268)
      float scrollW = innerW - 12.0f;
      float scrollH = 264.0f;

      struct GuideCard {
        const char* title;
        NVGcolor titleCol;
        std::vector<std::string> lines;
      };
      const std::vector<GuideCard> cards = {
        {
          "1. Thư mục quét & Cách chia Tab",
          gfx.ui(125, 211, 252, 255),
          {
            "• Đường dẫn gốc trên X55: /storage/roms/books/ (tự tạo khi mở app lần đầu).",
            "• Quét đệ quy toàn bộ thư mục con; tự bỏ qua file/thư mục ẩn bắt đầu bằng dấu . hoặc __MACOSX và thư mục rỗng.",
            "• Thứ tự Tab: 3 tab hệ thống cố định luôn đứng đầu (Tất cả → Đang đọc → ★ Yêu thích), tiếp theo là từng thư mục cấp 1 xếp theo bảng chữ cái tiếng Việt. Thư mục con sâu hơn sẽ gom vào tab cấp 1; file đặt thẳng ngoài books/ vào tab Thư mục gốc."
          }
        },
        {
          "2. Định dạng sách hỗ trợ",
          gfx.ui(110, 231, 183, 255),
          {
            ".epub — Sách chữ EPUB2/EPUB3, tự tách chương & phân trang",
            ".pdf — Tài liệu PDF, dựng trang nét cao & đọc meta ngầm",
            ".cbz — Truyện tranh ZIP chứa ảnh JPG, PNG, WEBP",
            ".txt — Văn bản thuần UTF-8, tự chia đoạn & phân trang"
          }
        },
        {
          "3. Mức độ ưu tiên đọc Ảnh bìa (Cover)",
          gfx.ui(252, 211, 77, 255),
          {
            "• Ưu tiên #1 (Cao nhất): Ảnh rời cùng tên file sách trong cùng thư mục (.jpg .jpeg .png .webp — vd: DeMen.epub + DeMen.jpg).",
            "• Ưu tiên #2: Ảnh tên cover (.jpg .jpeg .png .webp) nằm cùng thư mục với sách.",
            "• Ưu tiên #3: Ảnh tên bìa / bia (.jpg .jpeg .png .webp) nằm cùng thư mục với sách.",
            "• Ưu tiên #4: Ảnh nhúng trong metadata của sách (EPUB: cover-image / <meta name=\"cover\"> / guide / trang bìa).",
            "• Ưu tiên #5: Ảnh hoặc trang đầu tiên trong sách (CBZ trang ảnh 1, PDF trang 1, EPUB ảnh đầu tiên); nếu không có sẽ tạo bìa tối giản."
          }
        },
        {
          "4. Cách đọc Tên sách, Tác giả & Số trang",
          gfx.ui(125, 211, 252, 255),
          {
            "• EPUB: Đọc dc:title / dc:creator / dc:description trong OPF; ước lượng ~1.120 ký tự/trang khi quét và phân trang chuẩn khi mở đọc.",
            "• CBZ: Tên sách lấy theo tên file (đổi _ thành khoảng trắng), tác giả Truyện Tranh, số trang = tổng số ảnh hợp lệ (xếp tự nhiên 1, 2, 10...).",
            "• PDF / TXT: PDF đọc ngầm Title, Author & số trang thực bằng bộ giải mã PDF; TXT lấy tên file và tính trang theo độ dài văn bản (~1.120 ký tự/trang)."
          }
        },
        {
          "5. Cache & Giữ tiến trình khi chép thêm sách",
          gfx.ui(110, 231, 183, 255),
          {
            "Danh mục & bìa lưu ở data/cache.json và cache/thumbs/; tiến trình đọc lưu riêng tại data/progress.json (sao lưu tại books/.cozyread_progress.json). Khi chép thêm sách mới và bấm Quét lại thư mục Books, tiến trình đọc của sách cũ vẫn giữ nguyên; sách đã xóa khỏi thẻ nhớ sẽ tự gỡ khỏi danh sách và dọn ảnh cache thừa."
          }
        }
      };

      nvgFontFace(vg, "sans");
      nvgFontSize(vg, 10.5f);
      float totalH = 0.0f;
      std::vector<std::vector<std::vector<std::string>>> wrapped(cards.size());
      std::vector<float> cardHeights(cards.size());
      for (size_t i = 0; i < cards.size(); ++i) {
        float h = 30.0f;
        for (const auto& para : cards[i].lines) {
          auto wl = Gfx::wrapTextLines(vg, para, scrollW - 20.0f);
          h += wl.size() * 15.5f + 4.0f;
          wrapped[i].push_back(std::move(wl));
        }
        h += 6.0f;
        cardHeights[i] = h;
        totalH += h + 8.0f;
      }
      outCopyMaxScrollY = std::max(0.0f, totalH - scrollH);
      float clampedCopy = std::clamp(copyTargetScrollY, 0.0f, outCopyMaxScrollY);
      copyScrollY_ = copyScrollY_ + (clampedCopy - copyScrollY_) * 0.25f;

      nvgSave(vg);
      nvgScissor(vg, ix, cY, scrollW, scrollH);
      float cyCard = cY - copyScrollY_;
      for (size_t i = 0; i < cards.size(); ++i) {
        float ch = cardHeights[i];
        Gfx::drawFlushRect(vg, ix, cyCard, scrollW, ch, 8.0f,
                           gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
        nvgFontFace(vg, "sans-semi");
        nvgFontSize(vg, 10.5f);
        nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
        nvgFillColor(vg, cards[i].titleCol);
        nvgText(vg, ix + 10.0f, cyCard + 8.0f, cards[i].title, nullptr);

        float py2 = cyCard + 28.0f;
        nvgFontFace(vg, "sans");
        nvgFontSize(vg, 10.5f);
        nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
        for (const auto& wl : wrapped[i]) {
          for (const auto& ln : wl) {
            nvgText(vg, ix + 10.0f, py2, ln.c_str(), nullptr);
            py2 += 15.5f;
          }
          py2 += 4.0f;
        }
        cyCard += ch + 8.0f;
      }
      nvgRestore(vg);

      // Scrollbar
      if (outCopyMaxScrollY > 2.0f) {
        float trackX = ix + innerW - 4.5f;
        float trackY = cY + 4.0f;
        float trackH = scrollH - 8.0f;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, trackX, trackY, 2.5f, trackH, 1.25f);
        nvgFillColor(vg, gfx.ui(255, 255, 255, 20));
        nvgFill(vg);
        float thumbRatio = std::max(0.16f, scrollH / totalH);
        float thumbH = trackH * thumbRatio;
        float thumbY = trackY + (copyScrollY_ / outCopyMaxScrollY) * (trackH - thumbH);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, trackX, thumbY, 2.5f, thumbH, 1.25f);
        nvgFillColor(vg, gfx.ui(255, 255, 255, 89));
        nvgFill(vg);
      }
    }

  } else {
    // About Tab
    float ay = bodyY;
    NVGpaint heroGrad = nvgLinearGradient(vg, ix, ay, ix + innerW, ay + 64.0f,
                                          gfx.ui(14, 165, 233, 30), gfx.ui(16, 185, 129, 30));
    nvgBeginPath(vg);
    nvgRoundedRect(vg, ix, ay, innerW, 64.0f, 12.0f);
    nvgFillPaint(vg, heroGrad);
    nvgFill(vg);
    Gfx::drawFlushRect(vg, ix, ay, innerW, 64.0f, 12.0f, nvgRGBA(0, 0, 0, 0),
                       gfx.ui(255, 255, 255, 26), 1.0f, true);
    Gfx::drawFlushRect(vg, ix + 12.0f, ay + 12.0f, 40.0f, 40.0f, 10.0f,
                       gfx.ui(14, 165, 233, 51), gfx.ui(56, 189, 248, 102), 1.0f, true);
    drawIcon(vg, IconId::Library, ix + 22.0f, ay + 22.0f, 20.0f, gfx.ui(125, 211, 252, 255));

    nvgFontFace(vg, "display-bold");
    nvgFontSize(vg, 14.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 64.0f, ay + 15.0f, "CozyRead", nullptr);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.5f);
    nvgFillColor(vg, gfx.ui(203, 213, 225, 255));
    nvgText(vg, ix + 64.0f, ay + 34.0f, "Ứng dụng đọc sách Native tối ưu cho Powkiddy X55 (ROCKNIX)", nullptr);

    Gfx::drawFlushRect(vg, ix + innerW - 72.0f, ay + 20.0f, 60.0f, 24.0f, 6.0f,
                       gfx.ui(16, 185, 129, 51), gfx.ui(52, 211, 153, 89), 1.0f, true);
    nvgFontFace(vg, "mono-semi");
    nvgFontSize(vg, 10.5f);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, gfx.ui(167, 243, 208, 255));
    nvgText(vg, ix + innerW - 42.0f, ay + 32.0f, "v1.0.0", nullptr);
    ay += 74.0f;

    // 2-col metadata grid
    float colW = (innerW - 8.0f) * 0.5f;
    Gfx::drawFlushRect(vg, ix, ay, colW, 44.0f, 8.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + 12.0f, ay + 7.0f, "Định dạng hỗ trợ", nullptr);
    nvgFontFace(vg, "mono-semi");
    nvgFontSize(vg, 11.0f);
    nvgFillColor(vg, gfx.ui(186, 230, 253, 255));
    nvgText(vg, ix + 12.0f, ay + 22.0f, "EPUB · PDF · CBZ · TXT", nullptr);

    float cx2 = ix + colW + 8.0f;
    Gfx::drawFlushRect(vg, cx2, ay, colW, 44.0f, 8.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, cx2 + 12.0f, ay + 7.0f, "Nền tảng", nullptr);
    nvgFontFace(vg, "sans-medium");
    nvgFontSize(vg, 11.0f);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, cx2 + 12.0f, ay + 22.0f, "ROCKNIX ARM64 · Native X55", nullptr);
    ay += 52.0f;

    Gfx::drawFlushRect(vg, ix, ay, innerW, 46.0f, 8.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + 12.0f, ay + 7.0f, "Tính năng nổi bật", nullptr);
    nvgFontSize(vg, 11.0f);
    nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
    nvgText(vg, ix + 12.0f, ay + 22.0f,
            "8 kiểu thư viện 2D/3D · Hiệu ứng lật trang 3D · Zoom 300% · Xoay 4 hướng · Điều khiển 100% phím vật lý",
            nullptr);
    ay += 56.0f;

    // Author card
    Gfx::drawFlushRect(vg, ix, ay, innerW, 54.0f, 12.0f,
                       gfx.ui(255, 255, 255, 10), gfx.ui(255, 255, 255, 20), 1.0f, true);
    nvgBeginPath(vg);
    nvgCircle(vg, ix + 30.0f, ay + 27.0f, 16.0f);
    nvgFillColor(vg, gfx.ui(245, 158, 11, 46));
    nvgFill(vg);
    nvgStrokeColor(vg, gfx.ui(251, 191, 36, 89));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);
    drawIcon(vg, IconId::User, ix + 22.0f, ay + 19.0f, 16.0f, gfx.ui(252, 211, 77, 255));
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + 56.0f, ay + 12.0f, "Tác giả & Phát triển", nullptr);
    nvgFontFace(vg, "sans-semi");
    nvgFontSize(vg, 12.0f);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + 56.0f, ay + 27.0f, "Nguyễn Mai Thăng", nullptr);

    nvgBeginPath(vg);
    nvgCircle(vg, ix + innerW - 30.0f, ay + 27.0f, 16.0f);
    nvgFillColor(vg, gfx.ui(14, 165, 233, 46));
    nvgFill(vg);
    nvgStrokeColor(vg, gfx.ui(56, 189, 248, 89));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);
    drawIcon(vg, IconId::MessageCircle, ix + innerW - 38.0f, ay + 19.0f, 16.0f, gfx.ui(125, 211, 252, 255));
    nvgFontFace(vg, "sans");
    nvgFontSize(vg, 10.0f);
    nvgTextAlign(vg, NVG_ALIGN_RIGHT | NVG_ALIGN_TOP);
    nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
    nvgText(vg, ix + innerW - 56.0f, ay + 12.0f, "Liên hệ Zalo", nullptr);
    nvgFontFace(vg, "mono-semi");
    nvgFontSize(vg, 12.0f);
    nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
    nvgText(vg, ix + innerW - 56.0f, ay + 27.0f, "0981224492", nullptr);
  }

  nvgRestore(vg);
  nvgRestore(vg);
  nvgEndFrame(vg);
}

void ModalsRenderer::renderExitConfirmModal(Gfx& gfx) {
  NVGcontext* vg = gfx.vg();
  float popP = Gfx::cubicBezier(modalPopElapsed_, 0.16f, 1.0f, 0.30f, 1.0f);
  float sc = 0.93f + 0.07f * popP;
  float ty = 8.0f * (1.0f - popP);

  glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());

  nvgBeginPath(vg);
  nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
  nvgFillColor(vg, gfx.ui(0, 0, 0, static_cast<uint8_t>(178 * popP)));
  nvgFill(vg);

  nvgSave(vg);
  nvgGlobalAlpha(vg, popP);
  nvgTranslate(vg, LOGICAL_W * 0.5f, LOGICAL_H * 0.5f + ty);
  nvgScale(vg, sc, sc);
  nvgTranslate(vg, -LOGICAL_W * 0.5f, -LOGICAL_H * 0.5f);

  constexpr float mw = 380.0f;
  constexpr float mh = 172.0f;
  float mx = (LOGICAL_W - mw) * 0.5f;
  float my = (LOGICAL_H - mh) * 0.5f;
  Gfx::drawFlushRect(vg, mx, my, mw, mh, 12.0f,
                     gfx.ui(16, 21, 32, 245), gfx.ui(255, 255, 255, 38), 1.0f, true);

  float cx = LOGICAL_W * 0.5f;
  nvgBeginPath(vg);
  nvgCircle(vg, cx, my + 36.0f, 20.0f);
  nvgFillColor(vg, gfx.ui(244, 63, 94, 38));
  nvgFill(vg);
  nvgStrokeColor(vg, gfx.ui(251, 113, 133, 89));
  nvgStrokeWidth(vg, 1.0f);
  nvgStroke(vg);
  drawIcon(vg, IconId::LogOut, cx - 10.0f, my + 26.0f, 20.0f, gfx.ui(253, 164, 175, 255));

  nvgFontFace(vg, "sans-semi");
  nvgFontSize(vg, 14.0f);
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_TOP);
  nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
  nvgText(vg, cx, my + 66.0f, "Thoát ứng dụng CozyRead?", nullptr);

  nvgFontFace(vg, "sans");
  nvgFontSize(vg, 12.0f);
  nvgFillColor(vg, gfx.ui(148, 163, 184, 255));
  nvgText(vg, cx, my + 88.0f, "Tiến độ đọc và đánh dấu trang đã được tự động lưu lại.", nullptr);

  float by = my + 120.0f;
  Gfx::drawFlushRect(vg, cx - 122.0f, by, 86.0f, 30.0f, 8.0f,
                     gfx.ui(255, 255, 255, 26), nvgRGBA(0, 0, 0, 0), 0.0f);
  nvgFontFace(vg, "sans-medium");
  nvgFontSize(vg, 12.0f);
  nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
  nvgFillColor(vg, gfx.ui(226, 232, 240, 255));
  nvgText(vg, cx - 79.0f, by + 15.0f, "[B] Ở lại", nullptr);

  Gfx::drawFlushRect(vg, cx - 26.0f, by, 148.0f, 30.0f, 8.0f,
                     gfx.ui(244, 63, 94, 255), nvgRGBA(0, 0, 0, 0), 0.0f);
  nvgFontFace(vg, "sans-semi");
  nvgFillColor(vg, gfx.ui(255, 255, 255, 255));
  nvgText(vg, cx + 48.0f, by + 15.0f, "[A] Thoát về ROCKNIX", nullptr);

  nvgRestore(vg);
  nvgEndFrame(vg);
}

void ModalsRenderer::renderBookOpenAnim(Gfx& gfx, const BookItem& book, float progress01) {
  float p = Gfx::cubicBezier(std::clamp(progress01, 0.0f, 1.0f), 0.22f, 1.0f, 0.36f, 1.0f);

  float bgAlpha = 0.0f;
  if (p < 0.58f) {
    bgAlpha = 0.92f - (0.92f - 0.85f) * (p / 0.58f);
  } else {
    bgAlpha = 0.85f * (1.0f - (p - 0.58f) / 0.42f);
  }

  NVGcontext* vg = gfx.vg();
  glViewport(0, 0, gfx.fbWidth(), gfx.fbHeight());
  nvgBeginFrame(vg, LOGICAL_W, LOGICAL_H, gfx.dpr());
  nvgBeginPath(vg);
  nvgRect(vg, 0, 0, LOGICAL_W, LOGICAL_H);
  nvgFillColor(vg, gfx.ui(5, 8, 17, static_cast<uint8_t>(255 * bgAlpha)));
  nvgFill(vg);
  nvgEndFrame(vg);

  float tx = 0.0f, ty = 0.0f, sc = 1.0f, ry = 0.0f, op = 1.0f;
  if (p < 0.42f) {
    float t = p / 0.42f;
    op = 0.92f + 0.08f * t;
    ty = 10.0f * (1.0f - t);
    sc = 0.36f + (1.06f - 0.36f) * t;
    ry = 0.0f;
  } else {
    float t = (p - 0.42f) / 0.58f;
    op = 1.0f - t;
    tx = -37.0f * t; // -18% of 205px
    sc = 1.06f + 0.10f * t;
    ry = -102.0f * t;
  }

  CardDrawSpec spec;
  spec.book = &book;
  spec.centerX = LOGICAL_W * 0.5f;
  spec.centerY = LOGICAL_H * 0.5f;
  spec.cardW = 205.0f;
  spec.cardH = 273.33f;
  spec.cornerRadius = 12.0f;
  spec.tx = tx;
  spec.ty = ty;
  spec.rotateYDeg = ry;
  spec.scale = sc;
  spec.perspective = 1200.0f;
  spec.originX = -spec.cardW * 0.5f; // transform-origin: left center
  spec.opacity = op;
  spec.showProgress = false;
  spec.ringWidth = 1.0f;
  spec.ringColor = {125, 211, 252, 115};
  spec.glowRadius = 46.0f;
  spec.glowOffsetY = 24.0f;
  spec.glowColor = {0, 0, 0, 224};
  spec.zOrder = 1.0f;

  gfx.drawBookCards3D({spec});
}

} // namespace cozy
