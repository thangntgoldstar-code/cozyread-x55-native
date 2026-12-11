#pragma once

#include "Types.hpp"
#include <nanovg.h>

namespace cozy {

enum class IconId {
  Library = 0,
  Volume2,
  Volume1,
  VolumeX,
  BatteryFull,
  BatteryMedium,
  BatteryLow,
  BatteryWarning,
  BatteryCharging,
  ChevronLeft,
  ChevronRight,
  Columns3,
  Columns3Rotated, // Spotlight icon (Columns3 rotated 90deg)
  Columns2,
  Disc,
  Layers,
  Globe,
  Sparkles,
  LayoutGrid,
  Move,
  Folder,
  FolderOpen,
  FolderSync,
  ChevronsLeftRight,
  BookOpen,
  BookCopy,
  Search,
  Delete,
  CornerDownLeft,
  Info,
  Settings,
  Power,
  LogOut,
  Star,
  StarFilled,
  RotateCcw,
  RotateCw,
  Clock,
  FileText,
  Bookmark,
  BookmarkFilled,
  Check,
  List,
  Palette,
  SlidersHorizontal,
  Sun,
  Sunset,
  Trash2,
  Type,
  ZoomIn,
  Eye,
  EyeOff,
  ArrowUpDown,
  Gamepad2,
  MessageCircle,
  RefreshCw,
  User,
  Activity,
  Crop
};

// Draws exact 24x24 Lucide vector icon scaled to `size` at top-left (x, y)
void drawIcon(NVGcontext* vg,
              IconId icon,
              float x,
              float y,
              float size,
              NVGcolor color,
              float strokeWidth = 2.0f);

} // namespace cozy
