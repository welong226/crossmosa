#include "TxtChapterMatch.h"

#include <cstring>

namespace {

bool nextCp(const uint8_t* s, size_t n, size_t& i, uint32_t& cp) {
  if (i >= n) return false;
  const uint8_t c = s[i];
  if (c < 0x80) {
    cp = c;
    i += 1;
    return true;
  }
  if ((c & 0xE0) == 0xC0 && i + 1 < n && (s[i + 1] & 0xC0) == 0x80) {
    cp = (static_cast<uint32_t>(c & 0x1F) << 6) | (s[i + 1] & 0x3F);
    i += 2;
    return cp >= 0x80;
  }
  if ((c & 0xF0) == 0xE0 && i + 2 < n && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80) {
    cp = (static_cast<uint32_t>(c & 0x0F) << 12) | (static_cast<uint32_t>(s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
    i += 3;
    return cp >= 0x800;
  }
  if ((c & 0xF8) == 0xF0 && i + 3 < n && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80 &&
      (s[i + 3] & 0xC0) == 0x80) {
    cp = (static_cast<uint32_t>(c & 0x07) << 18) | (static_cast<uint32_t>(s[i + 1] & 0x3F) << 12) |
         (static_cast<uint32_t>(s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
    i += 4;
    return cp >= 0x10000;
  }
  i += 1;
  cp = 0xFFFD;
  return true;
}

bool isSpace(uint32_t cp) { return cp == ' ' || cp == '\t' || cp == 0x3000 || cp == '\r'; }

bool isNumeral(uint32_t cp) {
  if (cp >= '0' && cp <= '9') return true;
  if (cp >= 0xFF10 && cp <= 0xFF19) return true;
  switch (cp) {
    case 0x96F6:  // 零
    case 0x3007:  // 〇
    case 0x4E00:  // 一
    case 0x4E8C:  // 二
    case 0x4E09:  // 三
    case 0x56DB:  // 四
    case 0x4E94:  // 五
    case 0x516D:  // 六
    case 0x4E03:  // 七
    case 0x516B:  // 八
    case 0x4E5D:  // 九
    case 0x5341:  // 十
    case 0x767E:  // 百
    case 0x5343:  // 千
    case 0x842C:  // 萬
    case 0x5169:  // 兩
    case 0x4E24:  // 两
      return true;
    default:
      return false;
  }
}

void copyTrimmed(const uint8_t* bytes, size_t length, TxtChapterHit& out) {
  size_t begin = 0;
  while (begin < length) {
    size_t i = begin;
    uint32_t cp = 0;
    if (!nextCp(bytes, length, i, cp) || !isSpace(cp)) break;
    begin = i;
  }
  size_t end = length;
  while (end > begin && (bytes[end - 1] == ' ' || bytes[end - 1] == '\t' || bytes[end - 1] == '\r')) {
    end--;
  }
  size_t n = end - begin;
  if (n > 48) {
    n = 48;
    while (n > 0 && (bytes[begin + n] & 0xC0) == 0x80) n--;
  }
  out.titleLen = static_cast<uint8_t>(n);
  if (n > 0) memcpy(out.title, bytes + begin, n);
  out.title[n] = 0;
}

}  // namespace

bool txtLineIsChapter(const uint8_t* bytes, size_t length, TxtChapterHit& out) {
  size_t i = 0;
  uint32_t cp = 0;
  while (nextCp(bytes, length, i, cp) && isSpace(cp)) {
  }
  if (cp != 0x7B2C) return false;  // 第

  int numerals = 0;
  while (numerals < 16 && nextCp(bytes, length, i, cp) && isNumeral(cp)) {
    numerals++;
  }
  if (numerals == 0 || cp != 0x7AE0) return false;  // 章

  // 「章」後面若直接接文字（第三章的人走了），那是句子，不是章名。
  // 允許結尾、空白，或 ：:、．。等分隔，後面再接標題。
  size_t after = i;
  uint32_t next = 0;
  if (nextCp(bytes, length, after, next)) {
    const bool separator = isSpace(next) || next == 0xFF1A || next == ':' || next == 0x3001 || next == 0xFF0E ||
                           next == 0x3002 || next == 0xFF01 || next == '?' || next == 0xFF1F || next == '-' ||
                           next == 0x2014 || next == 0x00B7;
    if (!separator) return false;
  }

  copyTrimmed(bytes, length, out);
  return out.titleLen > 0;
}
