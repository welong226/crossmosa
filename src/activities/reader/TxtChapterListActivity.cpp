#include "TxtChapterListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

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
  if (txt) chapters = loadTxtChapters(*txt);
  selectorIndex = 0;
  for (size_t i = 0; i < chapters.size(); i++) {
    if (chapters[i].offset <= currentOffset) selectorIndex = static_cast<int>(i);
  }
  requestUpdate();
}

void TxtChapterListActivity::onExit() { Activity::onExit(); }

void TxtChapterListActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if (chapters.empty()) return;

  auto open = [this] {
    ProgressChangeResult result{};
    result.hasByteOffset = true;
    result.byteOffset = chapters[selectorIndex].offset;
    setResult(std::move(result));
    finish();
  };

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    open();
    return;
  }

  buttonNavigator.onNextRelease([this] {
    selectorIndex = ButtonNavigator::nextIndex(selectorIndex, static_cast<int>(chapters.size()));
    requestUpdate();
  });
  buttonNavigator.onPreviousRelease([this] {
    selectorIndex = ButtonNavigator::previousIndex(selectorIndex, static_cast<int>(chapters.size()));
    requestUpdate();
  });
  const int pageItems =
      GUI.getListPageItems(renderer.getScreenHeight() - gutterBottom(renderer) - kLineHeight, false);
  buttonNavigator.onNextContinuous([this, pageItems] {
    selectorIndex = ButtonNavigator::nextPageIndexClamped(selectorIndex, static_cast<int>(chapters.size()), pageItems);
    requestUpdate();
  });
  buttonNavigator.onPreviousContinuous([this, pageItems] {
    selectorIndex =
        ButtonNavigator::previousPageIndexClamped(selectorIndex, static_cast<int>(chapters.size()), pageItems);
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

  if (chapters.empty()) {
    renderer.drawText(UI_12_FONT_ID, contentX + 16, listY, tr(STR_NO_CHAPTERS));
  } else {
    GUI.drawList(
        renderer, Rect{contentX, listY, contentWidth, listHeight}, static_cast<int>(chapters.size()), selectorIndex,
        [this](int index) { return chapters[index].title; }, nullptr, nullptr);
  }

  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), chapters.empty() ? "" : tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
