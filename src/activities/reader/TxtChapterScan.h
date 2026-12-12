#pragma once

#include <Txt.h>

#include <cstdint>
#include <string>
#include <vector>

struct TxtChapter {
  uint32_t offset = 0;
  std::string title;
};

// 掃整份 txt，找出行首「第…章」。結果寫進快取資料夾的 chapters.bin，
// 檔案大小沒變就直接讀快取。最多保留 800 章，章名截到約 48 個位元組。
std::vector<TxtChapter> loadTxtChapters(const Txt& txt);
