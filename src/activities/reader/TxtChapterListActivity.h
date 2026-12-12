#pragma once

#include <Txt.h>

#include <atomic>

#include "../Activity.h"
#include "TxtChapterScan.h"
#include "util/ButtonNavigator.h"

class TxtChapterListActivity final : public Activity {
  Txt* txt;
  size_t currentOffset;
  ButtonNavigator buttonNavigator;
  TxtChapterList chapters;
  std::atomic<bool> scanDone{false};
  bool ready = false;
  int selectorIndex = 0;

 public:
  explicit TxtChapterListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Txt* txt,
                                  size_t currentOffset)
      : Activity("TxtChapterList", renderer, mappedInput), txt(txt), currentOffset(currentOffset) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool handleHomeGesture() override { return !ready; }
};
