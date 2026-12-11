#include "Icons.hpp"
#include <cmath>

namespace cozy {

namespace {

inline void moveTo(NVGcontext* vg, float x, float y) { nvgMoveTo(vg, x, y); }
inline void lineTo(NVGcontext* vg, float x, float y) { nvgLineTo(vg, x, y); }
inline void quadTo(NVGcontext* vg, float cx, float cy, float x, float y) {
  nvgQuadTo(vg, cx, cy, x, y);
}

void strokeRectRounded(NVGcontext* vg, float x, float y, float w, float h, float r) {
  nvgBeginPath(vg);
  nvgRoundedRect(vg, x, y, w, h, r);
  nvgStroke(vg);
}

void strokeCircle(NVGcontext* vg, float cx, float cy, float r) {
  nvgBeginPath(vg);
  nvgCircle(vg, cx, cy, r);
  nvgStroke(vg);
}

void strokeLine(NVGcontext* vg, float x1, float y1, float x2, float y2) {
  nvgBeginPath(vg);
  nvgMoveTo(vg, x1, y1);
  nvgLineTo(vg, x2, y2);
  nvgStroke(vg);
}

} // namespace

void drawIcon(NVGcontext* vg,
              IconId icon,
              float x,
              float y,
              float size,
              NVGcolor color,
              float strokeWidth) {
  const float scale = size / 24.0f;
  nvgSave(vg);
  nvgTranslate(vg, x, y);
  nvgScale(vg, scale, scale);
  nvgStrokeColor(vg, color);
  nvgFillColor(vg, color);
  nvgStrokeWidth(vg, strokeWidth);
  nvgLineCap(vg, NVG_ROUND);
  nvgLineJoin(vg, NVG_ROUND);

  switch (icon) {
    case IconId::Library:
      nvgBeginPath(vg);
      moveTo(vg, 16, 6); lineTo(vg, 20, 20);
      moveTo(vg, 12, 6); lineTo(vg, 12, 20);
      moveTo(vg, 8, 8);  lineTo(vg, 8, 20);
      moveTo(vg, 4, 4);  lineTo(vg, 4, 20);
      nvgStroke(vg);
      break;

    case IconId::Volume2:
    case IconId::Volume1:
    case IconId::VolumeX: {
      nvgBeginPath(vg);
      moveTo(vg, 11, 4.702f);
      lineTo(vg, 6, 9);
      lineTo(vg, 3, 9);
      quadTo(vg, 2, 9, 2, 10);
      lineTo(vg, 2, 14);
      quadTo(vg, 2, 15, 3, 15);
      lineTo(vg, 6, 15);
      lineTo(vg, 11, 19.298f);
      nvgClosePath(vg);
      nvgStroke(vg);
      if (icon == IconId::Volume2) {
        nvgBeginPath(vg);
        nvgArc(vg, 12, 12, 5, -0.785f, 0.785f, NVG_CW);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgArc(vg, 12, 12, 10, -0.785f, 0.785f, NVG_CW);
        nvgStroke(vg);
      } else if (icon == IconId::Volume1) {
        nvgBeginPath(vg);
        nvgArc(vg, 12, 12, 5, -0.785f, 0.785f, NVG_CW);
        nvgStroke(vg);
      } else {
        nvgBeginPath(vg);
        moveTo(vg, 22, 9); lineTo(vg, 16, 15);
        moveTo(vg, 16, 9); lineTo(vg, 22, 15);
        nvgStroke(vg);
      }
      break;
    }

    case IconId::BatteryFull:
    case IconId::BatteryMedium:
    case IconId::BatteryLow: {
      strokeRectRounded(vg, 2, 6, 16, 12, 2);
      strokeLine(vg, 22, 11, 22, 13);
      strokeLine(vg, 6, 10, 6, 14);
      if (icon == IconId::BatteryMedium || icon == IconId::BatteryFull) {
        strokeLine(vg, 10, 10, 10, 14);
      }
      if (icon == IconId::BatteryFull) {
        strokeLine(vg, 14, 10, 14, 14);
      }
      break;
    }

    case IconId::BatteryWarning:
      nvgBeginPath(vg);
      moveTo(vg, 14, 7); lineTo(vg, 16, 7);
      quadTo(vg, 18, 7, 18, 9); lineTo(vg, 18, 15);
      quadTo(vg, 18, 17, 16, 17); lineTo(vg, 14, 17);
      moveTo(vg, 6, 7); lineTo(vg, 4, 7);
      quadTo(vg, 2, 7, 2, 9); lineTo(vg, 2, 15);
      quadTo(vg, 2, 17, 4, 17); lineTo(vg, 6, 17);
      moveTo(vg, 10, 7); lineTo(vg, 10, 13);
      moveTo(vg, 10, 17); lineTo(vg, 10, 17.01f);
      moveTo(vg, 22, 11); lineTo(vg, 22, 13);
      nvgStroke(vg);
      break;

    case IconId::BatteryCharging:
      nvgBeginPath(vg);
      moveTo(vg, 15, 7); lineTo(vg, 16, 7);
      quadTo(vg, 18, 7, 18, 9); lineTo(vg, 18, 15);
      quadTo(vg, 18, 17, 16, 17); lineTo(vg, 13.5f, 17);
      moveTo(vg, 6.5f, 17); lineTo(vg, 4, 17);
      quadTo(vg, 2, 17, 2, 15); lineTo(vg, 2, 9);
      quadTo(vg, 2, 7, 4, 7); lineTo(vg, 6, 7);
      moveTo(vg, 11, 7); lineTo(vg, 8, 12); lineTo(vg, 12, 12); lineTo(vg, 9, 17);
      moveTo(vg, 22, 11); lineTo(vg, 22, 13);
      nvgStroke(vg);
      break;

    case IconId::ChevronLeft:
      nvgBeginPath(vg);
      moveTo(vg, 15, 18); lineTo(vg, 9, 12); lineTo(vg, 15, 6);
      nvgStroke(vg);
      break;

    case IconId::ChevronRight:
      nvgBeginPath(vg);
      moveTo(vg, 9, 18); lineTo(vg, 15, 12); lineTo(vg, 9, 6);
      nvgStroke(vg);
      break;

    case IconId::Columns3:
      strokeRectRounded(vg, 3, 3, 18, 18, 2);
      strokeLine(vg, 9, 3, 9, 21);
      strokeLine(vg, 15, 3, 15, 21);
      break;

    case IconId::Columns3Rotated:
      nvgSave(vg);
      nvgTranslate(vg, 12, 12);
      nvgRotate(vg, NVG_PI * 0.5f);
      nvgTranslate(vg, -12, -12);
      strokeRectRounded(vg, 3, 3, 18, 18, 2);
      strokeLine(vg, 9, 3, 9, 21);
      strokeLine(vg, 15, 3, 15, 21);
      nvgRestore(vg);
      break;

    case IconId::Columns2:
      strokeRectRounded(vg, 3, 3, 18, 18, 2);
      strokeLine(vg, 12, 3, 12, 21);
      break;

    case IconId::Disc:
      strokeCircle(vg, 12, 12, 10);
      strokeCircle(vg, 12, 12, 2);
      break;

    case IconId::Layers:
      nvgBeginPath(vg);
      moveTo(vg, 12, 2);
      lineTo(vg, 2, 7);
      lineTo(vg, 12, 12);
      lineTo(vg, 22, 7);
      nvgClosePath(vg);
      moveTo(vg, 2, 12); lineTo(vg, 12, 17); lineTo(vg, 22, 12);
      moveTo(vg, 2, 17); lineTo(vg, 12, 22); lineTo(vg, 22, 17);
      nvgStroke(vg);
      break;

    case IconId::Globe:
      strokeCircle(vg, 12, 12, 10);
      nvgBeginPath(vg);
      nvgEllipse(vg, 12, 12, 4, 10);
      nvgStroke(vg);
      strokeLine(vg, 2, 12, 22, 12);
      break;

    case IconId::Sparkles:
      nvgBeginPath(vg);
      moveTo(vg, 9.937f, 15.5f);
      quadTo(vg, 9.2f, 13.7f, 7.5f, 13.0f);
      lineTo(vg, 3.36f, 11.43f);
      quadTo(vg, 2.7f, 11.0f, 3.36f, 10.57f);
      lineTo(vg, 7.5f, 9.0f);
      quadTo(vg, 9.2f, 8.3f, 9.937f, 6.5f);
      lineTo(vg, 11.57f, 2.36f);
      quadTo(vg, 12.0f, 1.7f, 12.43f, 2.36f);
      lineTo(vg, 14.06f, 6.5f);
      quadTo(vg, 14.8f, 8.3f, 16.5f, 9.0f);
      lineTo(vg, 20.64f, 10.57f);
      quadTo(vg, 21.3f, 11.0f, 20.64f, 11.43f);
      lineTo(vg, 16.5f, 13.0f);
      quadTo(vg, 14.8f, 13.7f, 14.06f, 15.5f);
      lineTo(vg, 12.43f, 19.64f);
      quadTo(vg, 12.0f, 20.3f, 11.57f, 19.64f);
      nvgClosePath(vg);
      moveTo(vg, 20, 3); lineTo(vg, 20, 7);
      moveTo(vg, 22, 5); lineTo(vg, 18, 5);
      moveTo(vg, 4, 17); lineTo(vg, 4, 21);
      moveTo(vg, 6, 19); lineTo(vg, 2, 19);
      nvgStroke(vg);
      break;

    case IconId::LayoutGrid:
      strokeRectRounded(vg, 3, 3, 7, 7, 1);
      strokeRectRounded(vg, 14, 3, 7, 7, 1);
      strokeRectRounded(vg, 14, 14, 7, 7, 1);
      strokeRectRounded(vg, 3, 14, 7, 7, 1);
      break;

    case IconId::Move:
      nvgBeginPath(vg);
      moveTo(vg, 12, 2); lineTo(vg, 12, 22);
      moveTo(vg, 2, 12); lineTo(vg, 22, 12);
      moveTo(vg, 9, 5);  lineTo(vg, 12, 2); lineTo(vg, 15, 5);
      moveTo(vg, 9, 19); lineTo(vg, 12, 22); lineTo(vg, 15, 19);
      moveTo(vg, 5, 9);  lineTo(vg, 2, 12); lineTo(vg, 5, 15);
      moveTo(vg, 19, 9); lineTo(vg, 22, 12); lineTo(vg, 19, 15);
      nvgStroke(vg);
      break;

    case IconId::Folder:
      nvgBeginPath(vg);
      moveTo(vg, 20, 20); lineTo(vg, 4, 20);
      quadTo(vg, 2, 20, 2, 18); lineTo(vg, 2, 6);
      quadTo(vg, 2, 4, 4, 4); lineTo(vg, 7.9f, 4);
      quadTo(vg, 9.1f, 4, 9.7f, 4.9f); lineTo(vg, 10.7f, 6.1f);
      quadTo(vg, 11.3f, 7, 12.5f, 7); lineTo(vg, 20, 7);
      quadTo(vg, 22, 7, 22, 9); lineTo(vg, 22, 18);
      quadTo(vg, 22, 20, 20, 20);
      nvgStroke(vg);
      break;

    case IconId::FolderOpen:
      nvgBeginPath(vg);
      moveTo(vg, 4, 20); lineTo(vg, 19, 20);
      quadTo(vg, 20.6f, 20, 21, 18.4f); lineTo(vg, 22, 12.4f);
      quadTo(vg, 22.2f, 11, 20.6f, 11); lineTo(vg, 6.6f, 11);
      quadTo(vg, 5, 11, 4.6f, 12.6f); lineTo(vg, 3.1f, 18.6f);
      quadTo(vg, 2.8f, 20, 4, 20);
      moveTo(vg, 2, 16); lineTo(vg, 2, 6);
      quadTo(vg, 2, 4, 4, 4); lineTo(vg, 7.9f, 4);
      lineTo(vg, 10.7f, 7); lineTo(vg, 18, 7);
      quadTo(vg, 20, 7, 20, 9); lineTo(vg, 20, 11);
      nvgStroke(vg);
      break;

    case IconId::FolderSync:
      nvgBeginPath(vg);
      moveTo(vg, 9, 20); lineTo(vg, 4, 20);
      quadTo(vg, 2, 20, 2, 18); lineTo(vg, 2, 6);
      quadTo(vg, 2, 4, 4, 4); lineTo(vg, 8, 4);
      lineTo(vg, 10.6f, 7); lineTo(vg, 20, 7);
      quadTo(vg, 22, 7, 22, 9); lineTo(vg, 22, 10);
      moveTo(vg, 12, 14); lineTo(vg, 12, 11); lineTo(vg, 15, 11);
      nvgStroke(vg);
      nvgBeginPath(vg);
      nvgArc(vg, 17, 16, 4.5f, 3.6f, 6.0f, NVG_CW);
      nvgStroke(vg);
      nvgBeginPath(vg);
      nvgArc(vg, 17, 16, 4.5f, 0.5f, 2.8f, NVG_CW);
      nvgStroke(vg);
      break;

    case IconId::ChevronsLeftRight:
      nvgBeginPath(vg);
      moveTo(vg, 9, 7);  lineTo(vg, 4, 12); lineTo(vg, 9, 17);
      moveTo(vg, 15, 7); lineTo(vg, 20, 12); lineTo(vg, 15, 17);
      nvgStroke(vg);
      break;

    case IconId::BookOpen:
      nvgBeginPath(vg);
      moveTo(vg, 12, 7); lineTo(vg, 12, 21);
      moveTo(vg, 3, 18); quadTo(vg, 2, 18, 2, 17);
      lineTo(vg, 2, 4); quadTo(vg, 2, 3, 3, 3);
      lineTo(vg, 8, 3); quadTo(vg, 12, 3, 12, 7);
      quadTo(vg, 12, 3, 16, 3); lineTo(vg, 21, 3);
      quadTo(vg, 22, 3, 22, 4); lineTo(vg, 22, 17);
      quadTo(vg, 22, 18, 21, 18); lineTo(vg, 15, 18);
      quadTo(vg, 12, 18, 12, 21); quadTo(vg, 12, 18, 9, 18);
      nvgClosePath(vg);
      nvgStroke(vg);
      break;

    case IconId::BookCopy:
      nvgBeginPath(vg);
      moveTo(vg, 5, 7); lineTo(vg, 4, 7);
      quadTo(vg, 2, 7, 2, 9); lineTo(vg, 2, 20);
      quadTo(vg, 2, 22, 4, 22); lineTo(vg, 15, 22);
      moveTo(vg, 9, 14); lineTo(vg, 20, 14);
      moveTo(vg, 9, 2); lineTo(vg, 20, 2); lineTo(vg, 20, 18); lineTo(vg, 9, 18);
      quadTo(vg, 7, 18, 7, 16); lineTo(vg, 7, 4);
      quadTo(vg, 7, 2, 9, 2);
      nvgStroke(vg);
      break;

    case IconId::Search:
      strokeCircle(vg, 11, 11, 8);
      strokeLine(vg, 21, 21, 16.65f, 16.65f);
      break;

    case IconId::Delete:
      nvgBeginPath(vg);
      moveTo(vg, 10, 5); lineTo(vg, 20, 5);
      quadTo(vg, 22, 5, 22, 7); lineTo(vg, 22, 17);
      quadTo(vg, 22, 19, 20, 19); lineTo(vg, 10, 19);
      lineTo(vg, 3, 12);
      nvgClosePath(vg);
      moveTo(vg, 18, 9); lineTo(vg, 12, 15);
      moveTo(vg, 12, 9); lineTo(vg, 18, 15);
      nvgStroke(vg);
      break;

    case IconId::CornerDownLeft:
      nvgBeginPath(vg);
      moveTo(vg, 9, 10); lineTo(vg, 4, 15); lineTo(vg, 9, 20);
      moveTo(vg, 20, 4); lineTo(vg, 20, 11);
      quadTo(vg, 20, 15, 16, 15); lineTo(vg, 4, 15);
      nvgStroke(vg);
      break;

    case IconId::Info:
      strokeCircle(vg, 12, 12, 10);
      strokeLine(vg, 12, 16, 12, 12);
      strokeLine(vg, 12, 8, 12.01f, 8);
      break;

    case IconId::Settings:
      strokeCircle(vg, 12, 12, 3);
      for (int i = 0; i < 8; ++i) {
        float a = i * (NVG_PI * 0.25f);
        float c = std::cos(a);
        float s = std::sin(a);
        strokeLine(vg, 12 + c * 6.5f, 12 + s * 6.5f, 12 + c * 9.5f, 12 + s * 9.5f);
      }
      strokeCircle(vg, 12, 12, 6.8f);
      break;

    case IconId::Power:
      strokeLine(vg, 12, 2, 12, 12);
      nvgBeginPath(vg);
      nvgArc(vg, 12, 12, 8.5f, -0.82f, NVG_PI + 0.82f, NVG_CW);
      nvgStroke(vg);
      break;

    case IconId::LogOut:
      nvgBeginPath(vg);
      moveTo(vg, 9, 21); lineTo(vg, 5, 21);
      quadTo(vg, 3, 21, 3, 19); lineTo(vg, 3, 5);
      quadTo(vg, 3, 3, 5, 3); lineTo(vg, 9, 3);
      moveTo(vg, 16, 17); lineTo(vg, 21, 12); lineTo(vg, 16, 7);
      moveTo(vg, 21, 12); lineTo(vg, 9, 12);
      nvgStroke(vg);
      break;

    case IconId::Star:
    case IconId::StarFilled: {
      nvgBeginPath(vg);
      const float pts[10][2] = {
        {12.0f, 2.0f}, {14.9f, 8.6f}, {22.0f, 9.3f}, {16.6f, 14.0f}, {18.2f, 21.0f},
        {12.0f, 17.3f}, {5.8f, 21.0f}, {7.4f, 14.0f}, {2.0f, 9.3f}, {9.1f, 8.6f}
      };
      moveTo(vg, pts[0][0], pts[0][1]);
      for (int i = 1; i < 10; ++i) lineTo(vg, pts[i][0], pts[i][1]);
      nvgClosePath(vg);
      if (icon == IconId::StarFilled) nvgFill(vg);
      nvgStroke(vg);
      break;
    }

    case IconId::RotateCcw:
      nvgBeginPath(vg);
      nvgArc(vg, 12, 12, 9, 3.65f, 3.14f + 2.4f, NVG_CW);
      nvgStroke(vg);
      nvgBeginPath(vg);
      moveTo(vg, 3, 3); lineTo(vg, 3, 8); lineTo(vg, 8, 8);
      nvgStroke(vg);
      break;

    case IconId::RotateCw:
      nvgBeginPath(vg);
      nvgArc(vg, 12, 12, 9, -0.55f, 3.65f, NVG_CW);
      nvgStroke(vg);
      nvgBeginPath(vg);
      moveTo(vg, 21, 3); lineTo(vg, 21, 8); lineTo(vg, 16, 8);
      nvgStroke(vg);
      break;

    case IconId::Clock:
      strokeCircle(vg, 12, 12, 10);
      nvgBeginPath(vg);
      moveTo(vg, 12, 6); lineTo(vg, 12, 12); lineTo(vg, 16, 14);
      nvgStroke(vg);
      break;

    case IconId::FileText:
      nvgBeginPath(vg);
      moveTo(vg, 15, 2); lineTo(vg, 6, 2);
      quadTo(vg, 4, 2, 4, 4); lineTo(vg, 4, 20);
      quadTo(vg, 4, 22, 6, 22); lineTo(vg, 18, 22);
      quadTo(vg, 20, 22, 20, 20); lineTo(vg, 20, 7);
      nvgClosePath(vg);
      moveTo(vg, 14, 2); lineTo(vg, 14, 8); lineTo(vg, 20, 8);
      moveTo(vg, 16, 13); lineTo(vg, 8, 13);
      moveTo(vg, 16, 17); lineTo(vg, 8, 17);
      moveTo(vg, 10, 9); lineTo(vg, 8, 9);
      nvgStroke(vg);
      break;

    case IconId::Bookmark:
    case IconId::BookmarkFilled:
      nvgBeginPath(vg);
      moveTo(vg, 19, 21); lineTo(vg, 12, 17); lineTo(vg, 5, 21);
      lineTo(vg, 5, 5); quadTo(vg, 5, 3, 7, 3);
      lineTo(vg, 17, 3); quadTo(vg, 19, 3, 19, 5);
      nvgClosePath(vg);
      if (icon == IconId::BookmarkFilled) nvgFill(vg);
      nvgStroke(vg);
      break;

    case IconId::Check:
      nvgBeginPath(vg);
      moveTo(vg, 20, 6); lineTo(vg, 9, 17); lineTo(vg, 4, 12);
      nvgStroke(vg);
      break;

    case IconId::List:
      nvgBeginPath(vg);
      moveTo(vg, 3, 12); lineTo(vg, 3.01f, 12);
      moveTo(vg, 3, 18); lineTo(vg, 3.01f, 18);
      moveTo(vg, 3, 6);  lineTo(vg, 3.01f, 6);
      moveTo(vg, 8, 12); lineTo(vg, 21, 12);
      moveTo(vg, 8, 18); lineTo(vg, 21, 18);
      moveTo(vg, 8, 6);  lineTo(vg, 21, 6);
      nvgStroke(vg);
      break;

    case IconId::Palette:
      strokeCircle(vg, 12, 12, 9.5f);
      nvgBeginPath(vg);
      nvgCircle(vg, 8.5f, 10.5f, 1.2f);
      nvgCircle(vg, 12, 7.8f, 1.2f);
      nvgCircle(vg, 15.8f, 10.5f, 1.2f);
      nvgCircle(vg, 14.5f, 15.2f, 1.8f);
      nvgFill(vg);
      break;

    case IconId::SlidersHorizontal:
      nvgBeginPath(vg);
      moveTo(vg, 21, 4);  lineTo(vg, 14, 4);
      moveTo(vg, 10, 4);  lineTo(vg, 3, 4);
      moveTo(vg, 21, 12); lineTo(vg, 12, 12);
      moveTo(vg, 8, 12);  lineTo(vg, 3, 12);
      moveTo(vg, 21, 20); lineTo(vg, 16, 20);
      moveTo(vg, 12, 20); lineTo(vg, 3, 20);
      moveTo(vg, 14, 2);  lineTo(vg, 14, 6);
      moveTo(vg, 8, 10);  lineTo(vg, 8, 14);
      moveTo(vg, 16, 18); lineTo(vg, 16, 22);
      nvgStroke(vg);
      break;

    case IconId::Sun:
      strokeCircle(vg, 12, 12, 4);
      strokeLine(vg, 12, 2, 12, 4);
      strokeLine(vg, 12, 20, 12, 22);
      strokeLine(vg, 4.93f, 4.93f, 6.34f, 6.34f);
      strokeLine(vg, 17.66f, 17.66f, 19.07f, 19.07f);
      strokeLine(vg, 2, 12, 4, 12);
      strokeLine(vg, 20, 12, 22, 12);
      strokeLine(vg, 6.34f, 17.66f, 4.93f, 19.07f);
      strokeLine(vg, 19.07f, 4.93f, 17.66f, 6.34f);
      break;

    case IconId::Sunset:
      strokeLine(vg, 12, 10, 12, 2);
      nvgBeginPath(vg);
      moveTo(vg, 16, 6); lineTo(vg, 12, 10); lineTo(vg, 8, 6);
      moveTo(vg, 4.93f, 10.93f); lineTo(vg, 6.34f, 12.34f);
      moveTo(vg, 2, 18); lineTo(vg, 4, 18);
      moveTo(vg, 20, 18); lineTo(vg, 22, 18);
      moveTo(vg, 19.07f, 10.93f); lineTo(vg, 17.66f, 12.34f);
      moveTo(vg, 22, 22); lineTo(vg, 2, 22);
      nvgStroke(vg);
      nvgBeginPath(vg);
      nvgArc(vg, 12, 18, 4, NVG_PI, 0, NVG_CW);
      nvgStroke(vg);
      break;

    case IconId::Trash2:
      nvgBeginPath(vg);
      moveTo(vg, 3, 6); lineTo(vg, 21, 6);
      moveTo(vg, 19, 6); lineTo(vg, 19, 20);
      quadTo(vg, 19, 22, 17, 22); lineTo(vg, 7, 22);
      quadTo(vg, 5, 22, 5, 20); lineTo(vg, 5, 6);
      moveTo(vg, 8, 6); lineTo(vg, 8, 4);
      quadTo(vg, 8, 2, 10, 2); lineTo(vg, 14, 2);
      quadTo(vg, 16, 2, 16, 4); lineTo(vg, 16, 6);
      moveTo(vg, 10, 11); lineTo(vg, 10, 17);
      moveTo(vg, 14, 11); lineTo(vg, 14, 17);
      nvgStroke(vg);
      break;

    case IconId::Type:
      nvgBeginPath(vg);
      moveTo(vg, 4, 7); lineTo(vg, 4, 4); lineTo(vg, 20, 4); lineTo(vg, 20, 7);
      moveTo(vg, 9, 20); lineTo(vg, 15, 20);
      moveTo(vg, 12, 4); lineTo(vg, 12, 20);
      nvgStroke(vg);
      break;

    case IconId::ZoomIn:
      strokeCircle(vg, 11, 11, 8);
      strokeLine(vg, 21, 21, 16.65f, 16.65f);
      strokeLine(vg, 11, 8, 11, 14);
      strokeLine(vg, 8, 11, 14, 11);
      break;

    case IconId::Eye:
      nvgBeginPath(vg);
      moveTo(vg, 2, 12);
      quadTo(vg, 6, 5, 12, 5);
      quadTo(vg, 18, 5, 22, 12);
      quadTo(vg, 18, 19, 12, 19);
      quadTo(vg, 6, 19, 2, 12);
      nvgStroke(vg);
      strokeCircle(vg, 12, 12, 3);
      break;

    case IconId::EyeOff:
      nvgBeginPath(vg);
      moveTo(vg, 2, 12);
      quadTo(vg, 6, 5, 12, 5);
      quadTo(vg, 18, 5, 22, 12);
      quadTo(vg, 18, 19, 12, 19);
      quadTo(vg, 6, 19, 2, 12);
      nvgStroke(vg);
      strokeCircle(vg, 12, 12, 3);
      strokeLine(vg, 2, 2, 22, 22);
      break;

    case IconId::ArrowUpDown:
      nvgBeginPath(vg);
      moveTo(vg, 21, 16); lineTo(vg, 17, 20); lineTo(vg, 13, 16);
      moveTo(vg, 17, 20); lineTo(vg, 17, 4);
      moveTo(vg, 3, 8); lineTo(vg, 7, 4); lineTo(vg, 11, 8);
      moveTo(vg, 7, 4); lineTo(vg, 7, 20);
      nvgStroke(vg);
      break;

    case IconId::Gamepad2:
      strokeRectRounded(vg, 2, 6, 20, 12, 4);
      strokeLine(vg, 6, 11, 10, 11);
      strokeLine(vg, 8, 9, 8, 13);
      strokeLine(vg, 15, 12, 15.01f, 12);
      strokeLine(vg, 18, 10, 18.01f, 10);
      break;

    case IconId::MessageCircle:
      nvgBeginPath(vg);
      moveTo(vg, 7.9f, 20);
      nvgArc(vg, 12, 12, 9, 2.25f, 2.25f + 5.75f, NVG_CW);
      lineTo(vg, 2, 22);
      nvgClosePath(vg);
      nvgStroke(vg);
      break;

    case IconId::RefreshCw:
      nvgBeginPath(vg);
      nvgArc(vg, 12, 12, 8.8f, -0.4f, 2.3f, NVG_CW);
      nvgStroke(vg);
      nvgBeginPath(vg);
      nvgArc(vg, 12, 12, 8.8f, 2.75f, 5.45f, NVG_CW);
      nvgStroke(vg);
      nvgBeginPath(vg);
      moveTo(vg, 21, 3); lineTo(vg, 21, 8); lineTo(vg, 16, 8);
      moveTo(vg, 3, 21); lineTo(vg, 3, 16); lineTo(vg, 8, 16);
      nvgStroke(vg);
      break;

    case IconId::User:
      strokeCircle(vg, 12, 7, 4);
      nvgBeginPath(vg);
      moveTo(vg, 19, 21); lineTo(vg, 19, 19);
      quadTo(vg, 19, 15, 15, 15); lineTo(vg, 9, 15);
      quadTo(vg, 5, 15, 5, 19); lineTo(vg, 5, 21);
      nvgStroke(vg);
      break;

    case IconId::Activity:
      nvgBeginPath(vg);
      moveTo(vg, 22, 12);
      lineTo(vg, 18, 12);
      lineTo(vg, 15, 21);
      lineTo(vg, 9, 3);
      lineTo(vg, 6, 12);
      lineTo(vg, 2, 12);
      nvgStroke(vg);
      break;

    case IconId::Crop:
      nvgBeginPath(vg);
      moveTo(vg, 6, 2); lineTo(vg, 6, 16);
      quadTo(vg, 6, 18, 8, 18); lineTo(vg, 22, 18);
      moveTo(vg, 18, 22); lineTo(vg, 18, 8);
      quadTo(vg, 18, 6, 16, 6); lineTo(vg, 2, 6);
      nvgStroke(vg);
      break;
  }

  nvgRestore(vg);
}

} // namespace cozy
