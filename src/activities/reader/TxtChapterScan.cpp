#include "TxtChapterScan.h"

#include <HalStorage.h>
#include <Logging.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "TxtChapterMatch.h"

namespace {

constexpr uint32_t kMagic = 0x32484354;  // 'TCH2' little-endian
constexpr size_t kMaxChapters = 2048;
constexpr size_t kMaxTitleBytes = 48;
constexpr size_t kMaxLineBytes = 180;
constexpr size_t kRecord = 4 + 1 + kMaxTitleBytes;

void write32(uint8_t* b, uint32_t v) {
  b[0] = static_cast<uint8_t>(v);
  b[1] = static_cast<uint8_t>(v >> 8);
  b[2] = static_cast<uint8_t>(v >> 16);
  b[3] = static_cast<uint8_t>(v >> 24);
}

uint32_t read32(const uint8_t* b) { return b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24); }

bool readFull(HalFile& f, uint8_t* dst, size_t n) {
  size_t got = 0;
  while (got < n) {
    const int r = f.read(dst + got, n - got);
    if (r <= 0) return false;
    got += static_cast<size_t>(r);
  }
  return true;
}

bool writeHeader(HalFile& f, uint32_t fileSize, uint16_t count) {
  uint8_t head[10];
  write32(head, kMagic);
  write32(head + 4, fileSize);
  head[8] = static_cast<uint8_t>(count);
  head[9] = static_cast<uint8_t>(count >> 8);
  return f.write(head, sizeof(head)) == sizeof(head);
}

bool writeRecord(HalFile& f, uint32_t offset, const TxtChapterHit& hit) {
  uint8_t rec[kRecord] = {};
  write32(rec, offset);
  rec[4] = hit.titleLen;
  if (hit.titleLen > 0) memcpy(rec + 5, hit.title, hit.titleLen);
  return f.write(rec, sizeof(rec)) == sizeof(rec);
}

size_t scan(const Txt& txt, HalFile& out) {
  const size_t fileSize = txt.getFileSize();
  constexpr size_t kChunk = 1024;
  uint8_t* buf = static_cast<uint8_t*>(malloc(kChunk));
  if (!buf) return 0;
  char line[kMaxLineBytes];
  size_t lineLen = 0;
  size_t lineStart = 0;
  bool skippingLong = false;
  size_t found = 0;

  auto consider = [&](size_t start) {
    if (skippingLong || found >= kMaxChapters || start > 0xFFFFFFFFu) return;
    TxtChapterHit hit;
    if (!txtLineIsChapter(reinterpret_cast<const uint8_t*>(line), lineLen, hit)) return;
    if (!writeRecord(out, static_cast<uint32_t>(start), hit)) return;
    found++;
  };

  size_t pos = 0;
  size_t sinceYield = 0;
  while (pos < fileSize && found < kMaxChapters) {
    const size_t n = std::min(kChunk, fileSize - pos);
    if (!txt.readContentExact(buf, pos, n)) break;
    sinceYield += n;
    if (sinceYield >= 32768) {
      sinceYield = 0;
      vTaskDelay(1);
    }
    for (size_t i = 0; i < n; i++) {
      if (buf[i] == '\n') {
        consider(lineStart);
        lineLen = 0;
        skippingLong = false;
        lineStart = pos + i + 1;
      } else if (!skippingLong) {
        if (lineLen < kMaxLineBytes) {
          line[lineLen++] = static_cast<char>(buf[i]);
        } else {
          skippingLong = true;
        }
      }
    }
    pos += n;
  }
  if (lineLen > 0 && !skippingLong) consider(lineStart);
  free(buf);
  return found;
}

bool loadOffsets(const std::string& path, uint32_t fileSize, TxtChapterList& out) {
  HalFile f;
  if (!Storage.openFileForRead("TCH", path, f)) return false;
  uint8_t head[10];
  if (!readFull(f, head, sizeof(head))) return false;
  const uint16_t count = head[8] | (head[9] << 8);
  if (read32(head) != kMagic || read32(head + 4) != fileSize || count > kMaxChapters) return false;
  if (count == 0) {
    out.count = 0;
    return true;
  }
  auto* offsets = static_cast<uint32_t*>(malloc(count * sizeof(uint32_t)));
  if (!offsets) return false;
  for (uint16_t i = 0; i < count; i++) {
    uint8_t rec[kRecord];
    if (!readFull(f, rec, sizeof(rec))) {
      free(offsets);
      return false;
    }
    offsets[i] = read32(rec);
  }
  out.offsets = offsets;
  out.count = count;
  out.path = path;
  return true;
}

}  // namespace

void releaseTxtChapters(TxtChapterList& list) {
  free(list.offsets);
  list.offsets = nullptr;
  list.count = 0;
  list.path.clear();
}

std::string txtChapterTitle(const TxtChapterList& list, size_t index) {
  if (!list.offsets || index >= list.count || list.path.empty()) return {};
  HalFile f;
  if (!Storage.openFileForRead("TCH", list.path, f)) return {};
  if (!f.seek(10 + index * kRecord)) return {};
  uint8_t rec[kRecord];
  if (!readFull(f, rec, sizeof(rec))) return {};
  const uint8_t n = rec[4] > kMaxTitleBytes ? 0 : rec[4];
  return std::string(reinterpret_cast<char*>(rec + 5), n);
}

TxtChapterList loadTxtChapters(const Txt& txt) {
  TxtChapterList list;
  const size_t fileSize = txt.getFileSize();
  if (fileSize > 0xFFFFFFFFu) return list;
  const std::string path = txt.getCachePath() + "/chapters.bin";
  if (loadOffsets(path, static_cast<uint32_t>(fileSize), list)) {
    LOG_DBG("TCH", "chapters=%u cached", static_cast<unsigned>(list.count));
    return list;
  }
  releaseTxtChapters(list);
  txt.setupCacheDir();
  const std::string tmp = path + ".tmp";
  {
    HalFile out;
    if (!Storage.openFileForWrite("TCH", tmp, out)) return list;
    if (!writeHeader(out, static_cast<uint32_t>(fileSize), 0)) return list;
    const size_t found = scan(txt, out);
    if (!out.seek(0) || !writeHeader(out, static_cast<uint32_t>(fileSize), static_cast<uint16_t>(found))) return list;
    out.flush();
    out.close();
  }
  Storage.remove(path.c_str());
  if (!Storage.rename(tmp.c_str(), path.c_str())) return list;
  loadOffsets(path, static_cast<uint32_t>(fileSize), list);
  LOG_DBG("TCH", "chapters=%u", static_cast<unsigned>(list.count));
  return list;
}
