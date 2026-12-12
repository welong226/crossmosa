#pragma once

#include <Txt.h>

#include <vector>

#include "../Activity.h"
#include "TxtChapterScan.h"
#include "util/ButtonNavigator.h"

class TxtChapterListActivity final : public Activity {
  Txt* txt;
  size_t currentOffset;
  ButtonNavigator buttonNavigator;
  std::vector<TxtChapter> chapters;
  int selectorIndex = 0;

 public:
  explicit TxtChapterListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Txt* txt,
                                  size_t currentOffset)
      : Activity("TxtChapterList", renderer, mappedInput), txt(txt), currentOffset(currentOffset) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};
