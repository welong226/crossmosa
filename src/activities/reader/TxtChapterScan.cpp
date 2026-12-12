#include "TxtChapterScan.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>

#include "TxtChapterMatch.h"

namespace {

constexpr uint32_t kMagic = 0x31484354;  // 'TCH1' little-endian
constexpr size_t kMaxChapters = 800;
constexpr size_t kMaxTitleBytes = 48;
constexpr size_t kMaxLineBytes = 180;

void trimTitle(std::string& title) {
  if (title.size() <= kMaxTitleBytes) return;
  size_t n = kMaxTitleBytes;
  while (n > 0 && (static_cast<unsigned char>(title[n]) & 0xC0) == 0x80) n--;
  title.resize(n);
}

bool writeCache(const std::string& path, uint32_t fileSize, const std::vector<TxtChapter>& chapters) {
  std::string blob;
  blob.reserve(8 + chapters.size() * 24);
  auto append32 = [&](uint32_t v) {
    blob.push_back(static_cast<char>(v));
    blob.push_back(static_cast<char>(v >> 8));
    blob.push_back(static_cast<char>(v >> 16));
    blob.push_back(static_cast<char>(v >> 24));
  };
  append32(kMagic);
  append32(fileSize);
  const auto count = static_cast<uint16_t>(std::min(chapters.size(), kMaxChapters));
  blob.push_back(static_cast<char>(count));
  blob.push_back(static_cast<char>(count >> 8));
  for (uint16_t i = 0; i < count; i++) {
    append32(chapters[i].offset);
    const auto n = static_cast<uint8_t>(std::min(chapters[i].title.size(), kMaxTitleBytes));
    blob.push_back(static_cast<char>(n));
    blob.append(chapters[i].title, 0, n);
  }

  const std::string tmp = path + ".tmp";
  {
    HalFile f;
    if (!Storage.openFileForWrite("TCH", tmp, f)) return false;
    if (f.write(reinterpret_cast<const uint8_t*>(blob.data()), blob.size()) != blob.size()) return false;
    f.flush();
  }
  Storage.remove(path.c_str());
  return Storage.rename(tmp.c_str(), path.c_str());
}

bool readCache(const std::string& path, uint32_t fileSize, std::vector<TxtChapter>& out) {
  HalFile f;
  if (!Storage.openFileForRead("TCH", path, f)) return false;
  uint8_t head[10];
  if (f.read(head, sizeof(head)) != sizeof(head)) return false;
  const uint32_t magic = head[0] | (head[1] << 8) | (head[2] << 16) | (head[3] << 24);
  const uint32_t size = head[4] | (head[5] << 8) | (head[6] << 16) | (head[7] << 24);
  const uint16_t count = head[8] | (head[9] << 8);
  if (magic != kMagic || size != fileSize || count > kMaxChapters) return false;
  out.clear();
  out.reserve(count);
  for (uint16_t i = 0; i < count; i++) {
    uint8_t rec[5];
    if (f.read(rec, sizeof(rec)) != sizeof(rec)) return false;
    TxtChapter ch;
    ch.offset = rec[0] | (rec[1] << 8) | (rec[2] << 16) | (rec[3] << 24);
    const uint8_t n = rec[4];
    ch.title.resize(n);
    if (n > 0 && f.read(reinterpret_cast<uint8_t*>(&ch.title[0]), n) != n) return false;
    out.push_back(std::move(ch));
  }
  return true;
}

std::vector<TxtChapter> scan(const Txt& txt) {
  std::vector<TxtChapter> chapters;
  const size_t fileSize = txt.getFileSize();
  std::vector<uint8_t> buf(4096);
  std::string line;
  line.reserve(kMaxLineBytes);
  size_t lineStart = 0;
  bool skippingLong = false;

  auto consider = [&](size_t start) {
    if (skippingLong || chapters.size() >= kMaxChapters) return;
    TxtChapterHit hit;
    if (!txtLineIsChapter(reinterpret_cast<const uint8_t*>(line.data()), line.size(), hit)) return;
    trimTitle(hit.title);
    if (start > 0xFFFFFFFFu) return;
    chapters.push_back(TxtChapter{static_cast<uint32_t>(start), std::move(hit.title)});
  };

  size_t pos = 0;
  while (pos < fileSize && chapters.size() < kMaxChapters) {
    const size_t n = std::min(buf.size(), fileSize - pos);
    if (!txt.readContentExact(buf.data(), pos, n)) break;
    for (size_t i = 0; i < n; i++) {
      if (buf[i] == '\n') {
        consider(lineStart);
        line.clear();
        skippingLong = false;
        lineStart = pos + i + 1;
      } else if (!skippingLong) {
        if (line.size() < kMaxLineBytes) {
          line.push_back(static_cast<char>(buf[i]));
        } else {
          skippingLong = true;
        }
      }
    }
    pos += n;
  }
  if (!line.empty() && !skippingLong) consider(lineStart);
  return chapters;
}

}  // namespace

std::vector<TxtChapter> loadTxtChapters(const Txt& txt) {
  const size_t fileSize = txt.getFileSize();
  const std::string path = txt.getCachePath() + "/chapters.bin";
  std::vector<TxtChapter> chapters;
  if (fileSize <= 0xFFFFFFFFu && readCache(path, static_cast<uint32_t>(fileSize), chapters)) {
    return chapters;
  }
  txt.setupCacheDir();
  chapters = scan(txt);
  if (fileSize <= 0xFFFFFFFFu) {
    if (!writeCache(path, static_cast<uint32_t>(fileSize), chapters)) {
      LOG_ERR("TCH", "failed to cache chapter list");
    }
  }
  LOG_DBG("TCH", "chapters=%u", static_cast<unsigned>(chapters.size()));
  return chapters;
}
