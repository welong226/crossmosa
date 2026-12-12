#pragma once

#include <Txt.h>

#include <cstddef>
#include <cstdint>
#include <string>

struct TxtChapterList {
  uint32_t* offsets = nullptr;
  size_t count = 0;
  std::string path;
};

// 掃整份 txt，找出行首「第…章」。結果寫進快取資料夾的 chapters.bin。
// 記憶體裡只留位移，章名在畫清單時才從卡上讀。離開清單要呼叫 release。
// 最多 2048 章，章名截到 48 個位元組。
TxtChapterList loadTxtChapters(const Txt& txt);
void releaseTxtChapters(TxtChapterList& list);
std::string txtChapterTitle(const TxtChapterList& list, size_t index);
