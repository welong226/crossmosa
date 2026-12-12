#pragma once

#include <cstddef>
#include <cstdint>

// 行首「第…章」。數字可以是半形、全形，或中文數字（含十百千萬、兩/两、零/〇）。
// 「第」和「章」中間只能是數字。章名是整行去掉前後空白後的文字。
// 回傳 false 表示這一行不是章節。

struct TxtChapterHit {
  uint8_t titleLen = 0;
  char title[49] = {};
};

bool txtLineIsChapter(const uint8_t* bytes, size_t length, TxtChapterHit& out);
