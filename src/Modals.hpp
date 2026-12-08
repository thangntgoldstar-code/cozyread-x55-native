#pragma once

#include "BookStore.hpp"
#include "Gfx.hpp"
#include "Types.hpp"
#include <string>
#include <vector>

namespace cozy {

extern const char* KEYBOARD_ROWS[4][10];

class ModalsRenderer {
public:
  void update(float dt,
              bool searchOpen,
              bool infoOpen,
              bool settingsOpen,
              bool exitOpen,
              float bookOpenElapsed);

  bool isAnimating(bool settingsOpen, bool isRescanning) const;

  void renderSearchModal(Gfx& gfx,
                         const std::string& query,
                         const std::vector<const BookItem*>& results,
                         int selectedResultIndex,
                         int keyRow,
                         int keyCol,
                         const std::string& activeFolderLabel,
                         float timeSec);

  void renderBookInfoModal(Gfx& gfx,
                           const BookItem& book,
                           float targetScrollY,
                           float& outMaxScrollY);

  void renderSettingsModal(Gfx& gfx,
                           const AppSettings& settings,
                           LibraryViewMode viewMode,
                           SettingsTab activeTab,
                           GuideSubTab guideSubTab,
                           int activeRow,
                           bool isRescanning,
                           const std::string& rescanStatus,
                           float copyTargetScrollY,
                           float& outCopyMaxScrollY,
                           float timeSec);

  void renderExitConfirmModal(Gfx& gfx);

  void renderBookOpenAnim(Gfx& gfx, const BookItem& book, float progress01);

private:
  void resetPopIf(bool& wasOpen, bool isOpen);

  bool wasSearchOpen_ = false;
  bool wasInfoOpen_ = false;
  bool wasSettingsOpen_ = false;
  bool wasExitOpen_ = false;
  float modalPopElapsed_ = 1.0f;

  float searchStripScrollX_ = 0.0f;
  float infoScrollY_ = 0.0f;
  float copyScrollY_ = 0.0f;
  float settingsBodyH_ = 300.0f;
  float settingsTargetBodyH_ = 300.0f;
  float lastDt_ = 0.016f;
};

} // namespace cozy
