#include "TxtChapterListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <string>

#include "MappedInputManager.h"
#include "activities/ActivityResult.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr int kLineHeight = 60;

int gutterBottom(const GfxRenderer& renderer) {
  return renderer.getOrientation() == GfxRenderer::Orientation::Portrait ? 75 : 40;
}
}  // namespace

void TxtChapterListActivity::onEnter() {
  Activity::onEnter();
  // 掃書不能放在主迴圈：它的堆疊大約只有 8KB，SdFat 一讀就踩爆，看門狗也會重開機。
  // 16KB 的工作掃完才把清單交還來畫。
  if (txt) {
    // 堆疊放在靜態區。上次從堆積挖 16KB，掃章節再配字串就丟 bad_alloc，最後走到 terminate。
    static StackType_t scanStack[4096 / sizeof(StackType_t)];
    static StaticTask_t scanTcb;
    const auto created = xTaskCreateStatic(
        [](void* arg) {
          auto* self = static_cast<TxtChapterListActivity*>(arg);
          self->chapters = loadTxtChapters(*self->txt);
          self->scanDone.store(true, std::memory_order_release);
          vTaskDelete(nullptr);
        },
        "txtch", sizeof(scanStack), this, 1, scanStack, &scanTcb);
    if (created == nullptr) scanDone.store(true, std::memory_order_release);
  } else {
    scanDone.store(true, std::memory_order_release);
  }
  requestUpdate();
}

void TxtChapterListActivity::onExit() {
  while (!scanDone.load(std::memory_order_acquire)) vTaskDelay(1);
  releaseTxtChapters(chapters);
  Activity::onExit();
}

void TxtChapterListActivity::loop() {
  if (!ready) {
    if (scanDone.load(std::memory_order_acquire)) {
      selectorIndex = 0;
      for (size_t i = 0; i < chapters.count; i++) {
        if (chapters.offsets[i] <= currentOffset) selectorIndex = static_cast<int>(i);
      }
      ready = true;
      requestUpdate();
    }
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if (chapters.count == 0) return;

  auto open = [this] {
    ProgressChangeResult result{};
    result.hasByteOffset = true;
    result.byteOffset = chapters.offsets[selectorIndex];
    setResult(std::move(result));
    finish();
  };

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    open();
    return;
  }

  buttonNavigator.onNextRelease([this] {
    selectorIndex = ButtonNavigator::nextIndex(selectorIndex, static_cast<int>(chapters.count));
    requestUpdate();
  });
  buttonNavigator.onPreviousRelease([this] {
    selectorIndex = ButtonNavigator::previousIndex(selectorIndex, static_cast<int>(chapters.count));
    requestUpdate();
  });
  const int pageItems =
      GUI.getListPageItems(renderer.getScreenHeight() - gutterBottom(renderer) - kLineHeight, false);
  buttonNavigator.onNextContinuous([this, pageItems] {
    selectorIndex = ButtonNavigator::nextPageIndexClamped(selectorIndex, static_cast<int>(chapters.count), pageItems);
    requestUpdate();
  });
  buttonNavigator.onPreviousContinuous([this, pageItems] {
    selectorIndex =
        ButtonNavigator::previousPageIndexClamped(selectorIndex, static_cast<int>(chapters.count), pageItems);
    requestUpdate();
  });
}

void TxtChapterListActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto orientation = renderer.getOrientation();
  const bool isLandscapeCw = orientation == GfxRenderer::Orientation::LandscapeClockwise;
  const bool isLandscapeCcw = orientation == GfxRenderer::Orientation::LandscapeCounterClockwise;
  const bool isPortraitInverted = orientation == GfxRenderer::Orientation::PortraitInverted;
  const int hintGutterWidth = (isLandscapeCw || isLandscapeCcw) ? 40 : 0;
  const int contentX = isLandscapeCw ? hintGutterWidth : 0;
  const int contentWidth = renderer.getScreenWidth() - hintGutterWidth;
  const int contentY = isPortraitInverted ? 50 : 0;
  const int listY = contentY + kLineHeight;
  const int bottom = gutterBottom(renderer);
  const int listHeight = renderer.getScreenHeight() - bottom - listY;

  const int titleX =
      contentX + (contentWidth - renderer.getTextWidth(UI_12_FONT_ID, tr(STR_SELECT_CHAPTER), EpdFontFamily::BOLD)) / 2;
  renderer.drawText(UI_12_FONT_ID, titleX, 15 + contentY, tr(STR_SELECT_CHAPTER), true, EpdFontFamily::BOLD);

  if (!ready) {
    renderer.drawText(UI_12_FONT_ID, contentX + 16, listY, "掃描章節…");
  } else if (chapters.count == 0) {
    renderer.drawText(UI_12_FONT_ID, contentX + 16, listY, tr(STR_NO_CHAPTERS));
  } else {
    GUI.drawList(
        renderer, Rect{contentX, listY, contentWidth, listHeight}, static_cast<int>(chapters.count), selectorIndex,
        [this](int index) {
          return txtChapterTitle(chapters, static_cast<size_t>(index));
        },
        nullptr, nullptr);
  }

  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), chapters.count == 0 ? "" : tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
