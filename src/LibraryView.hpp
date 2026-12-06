#pragma once

#include "Gfx.hpp"
#include "Types.hpp"
#include <string>
#include <vector>

namespace cozy {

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
  float timeSec;
};

class LibraryView {
public:
  void update(float dt, const LibraryRenderContext& ctx);
  void render(Gfx& gfx, const LibraryRenderContext& ctx);

private:
  LibraryAnimState anim_;
};

} // namespace cozy
