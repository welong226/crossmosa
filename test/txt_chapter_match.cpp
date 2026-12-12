#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

#include "TxtChapterMatch.h"

static bool hit(const char* s) {
  TxtChapterHit out;
  const auto* b = reinterpret_cast<const uint8_t*>(s);
  return txtLineIsChapter(b, std::strlen(s), out);
}

static std::string titleOf(const char* s) {
  TxtChapterHit out;
  const auto* b = reinterpret_cast<const uint8_t*>(s);
  assert(txtLineIsChapter(b, std::strlen(s), out));
  return std::string(out.title, out.titleLen);
}

int main() {
  assert(hit("第一章"));
  assert(hit("第１章"));
  assert(hit("第123章"));
  assert(hit("第１２３章"));
  assert(hit("第一百二十三章"));
  assert(hit("  第二章 初入江湖"));
  assert(hit("第一章：初入江湖"));
  assert(titleOf("第一章 初入江湖") == "第一章 初入江湖");
  assert(!hit("Chapter 1"));
  assert(!hit("第一回"));
  assert(!hit("序章"));
  assert(!hit("第三章的人走了"));
  assert(!hit("這是第一章"));
  assert(!hit("第章"));
  std::cout << "ok\n";
}
