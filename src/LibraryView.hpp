#pragma once

#include "Gfx.hpp"
#include "Types.hpp"
#include <string>
#include <unordered_map>
#include <vector>

namespace cozy {

struct SphereBookPose {
  float x = 0.0f;
  float y = 0.0f;
  float scale = 1.0f;
  float opacity = 1.0f;
  float zOrder = 0.0f;
  float centerBlend = 0.0f;
  float reflOpacity = 0.0f;
};

struct LibraryAnimState {
  float animSelectedIdx = 0.0f;
  float animSphereTilt = 0.0f;
  float animScrollY = 0.0f;

  // Top folder ribbon horizontal slide animation (380ms cubic-bezier(0.22,1,0.36,1))
  float folderSlideStartPx = 0.0f;
  float folderSlideElapsed = 1.0f;
  int prevFolderIdx = 0;
  size_t prevFolderCount = 0;

  // View switcher pill label smooth expansion (500ms cubic-bezier(0.22,1,0.36,1))
  float modeExpand[8] = {1, 0, 0, 0, 0, 0, 0, 0};

  // Ambient wash color interpolation (700ms)
  float ambR = 56.0f, ambG = 189.0f, ambB = 248.0f, ambA = 72.0f;

  // Library stage view-enter animation (480ms scale 0.94->1, ty 8->0)
  float viewEnterElapsed = 1.0f;
  std::string lastViewKey;

  // Sphere mode simultaneous per-book transition (350ms ease-out matching web)
  std::unordered_map<std::string, SphereBookPose> sphereFromPoses;
  std::unordered_map<std::string, SphereBookPose> sphereCurPoses;
  float sphereAnimElapsed = 1.0f;
  int sphereLastIdx = -1;
  bool spherePosesValid = false;
};

struct LibraryRenderContext {
  const std::vector<BookItem>& filteredBooks;
  const std::vector<FolderTab>& folderTabs;
  const std::string& activeFolder;
  LibraryViewMode viewMode;
  int selectedIndex;
  float sphereTilt;
  const AppSettings& settings;
  const std::string& clockText;
  BatteryInfo battery;
  const std::string& toastText;
  SystemStats sysStats;
  float timeSec;
};

class LibraryView {
public:
  void update(float dt, const LibraryRenderContext& ctx);
  void render(Gfx& gfx, const LibraryRenderContext& ctx);
  bool isAnimating() const { return isActiveAnim_; }

private:
  LibraryAnimState anim_;
  bool isActiveAnim_ = false;
};

} // namespace cozy
