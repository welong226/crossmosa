#include <HalStorage.h>
#include <Logging.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

extern const uint16_t kEmbeddedBig5[];
extern const uint16_t kEmbeddedGbk[];

namespace {

constexpr uint32_t kMetaMagic = 0x58543855;  // 'U8TX' little-endian
constexpr size_t kBig5Count = 126 * 157;
constexpr size_t kGbkCount = 126 * 190;
constexpr const char* kBig5Path = "/encodings/big5.bin";
constexpr const char* kGbkPath = "/encodings/gbk.bin";

enum class Enc { Unknown, Utf8, Utf16Le, Utf16Be, Big5, Gbk };

bool readFull(HalFile& f, uint8_t* dst, size_t n) {
  size_t got = 0;
  while (got < n) {
    const int r = f.read(dst + got, n - got);
    if (r <= 0) return false;
    got += static_cast<size_t>(r);
  }
  return true;
}

uint32_t fnv(const uint8_t* p, size_t n, uint32_t h = 2166136261u) {
  for (size_t i = 0; i < n; i++) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h;
}

int big5Index(uint8_t b1, uint8_t b2) {
  if (b1 < 0x81 || b1 > 0xFE) return -1;
  int t;
  if (b2 >= 0x40 && b2 <= 0x7E) {
    t = b2 - 0x40;
  } else if (b2 >= 0xA1 && b2 <= 0xFE) {
    t = b2 - 0xA1 + 63;
  } else {
    return -1;
  }
  return (b1 - 0x81) * 157 + t;
}

int gbkIndex(uint8_t b1, uint8_t b2) {
  if (b1 < 0x81 || b1 > 0xFE) return -1;
  int t;
  if (b2 >= 0x40 && b2 <= 0x7E) {
    t = b2 - 0x40;
  } else if (b2 >= 0x80 && b2 <= 0xFE) {
    t = b2 - 0x80 + 63;
  } else {
    return -1;
  }
  return (b1 - 0x81) * 190 + t;
}

size_t encodeUtf8(uint32_t cp, uint8_t* o) {
  if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
  if (cp < 0x80) {
    o[0] = static_cast<uint8_t>(cp);
    return 1;
  }
  if (cp < 0x800) {
    o[0] = static_cast<uint8_t>(0xC0 | (cp >> 6));
    o[1] = static_cast<uint8_t>(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    o[0] = static_cast<uint8_t>(0xE0 | (cp >> 12));
    o[1] = static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F));
    o[2] = static_cast<uint8_t>(0x80 | (cp & 0x3F));
    return 3;
  }
  o[0] = static_cast<uint8_t>(0xF0 | (cp >> 18));
  o[1] = static_cast<uint8_t>(0x80 | ((cp >> 12) & 0x3F));
  o[2] = static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F));
  o[3] = static_cast<uint8_t>(0x80 | (cp & 0x3F));
  return 4;
}

void releaseTable(uint16_t* table) {
  if (table && table != kEmbeddedBig5 && table != kEmbeddedGbk) free(table);
}

uint16_t* loadTable(const char* path, size_t count) {
  if (strcmp(path, kBig5Path) == 0 && count == kBig5Count) return const_cast<uint16_t*>(kEmbeddedBig5);
  if (strcmp(path, kGbkPath) == 0 && count == kGbkCount) return const_cast<uint16_t*>(kEmbeddedGbk);
  if (!Storage.exists(path)) return nullptr;
  HalFile f;
  if (!Storage.openFileForRead("TXT", path, f)) return nullptr;
  if (f.size() != count * 2) {
    LOG_ERR("TXT", "encoding table size mismatch: %s", path);
    return nullptr;
  }
  auto* table = static_cast<uint16_t*>(malloc(count * 2));
  if (!table) return nullptr;
  if (!readFull(f, reinterpret_cast<uint8_t*>(table), count * 2)) {
    free(table);
    return nullptr;
  }
  return table;
}

int scoreTable(const uint8_t* sample, size_t n, const uint16_t* table, bool big5) {
  int score = 0;
  size_t i = 0;
  while (i < n) {
    if (sample[i] < 0x80) {
      i++;
      continue;
    }
    if (i + 1 >= n) break;
    const int idx = big5 ? big5Index(sample[i], sample[i + 1]) : gbkIndex(sample[i], sample[i + 1]);
    if (idx >= 0 && table[idx] != 0) {
      score++;
      i += 2;
    } else {
      i++;
    }
  }
  return score;
}

struct Probe {
  Enc enc = Enc::Unknown;
  int big5 = 0;
  int gbk = 0;
};

Probe probeFile(const std::string& path, size_t size) {
  Probe out;
  HalFile f;
  if (!Storage.openFileForRead("TXT", path, f)) return out;

  constexpr size_t kChunk = 1024;
  uint8_t buf[kChunk];
  size_t seen = 0;
  size_t nul = 0;
  size_t nulAt = 0;
  bool utf8 = true;
  int need = 0;
  int got = 0;
  uint8_t minC = 0x80;
  uint8_t maxC = 0xBF;
  uint8_t bom[2] = {};
  size_t bomN = 0;

  while (seen < size) {
    const size_t n = size - seen > kChunk ? kChunk : size - seen;
    if (!readFull(f, buf, n)) {
      utf8 = false;
      break;
    }
    if (bomN < 2) {
      const size_t take = n < 2 - bomN ? n : 2 - bomN;
      memcpy(bom + bomN, buf, take);
      bomN += take;
    }
    if (nulAt < 4096) {
      const size_t m = nulAt + n > 4096 ? 4096 - nulAt : n;
      for (size_t i = 0; i < m; i++) {
        if (buf[i] == 0) nul++;
      }
      nulAt += m;
    }
    if (utf8) {
      for (size_t i = 0; i < n; i++) {
        const uint8_t c = buf[i];
        if (need == 0) {
          if (c < 0x80) {
            if (c == 0) utf8 = false;
            continue;
          }
          if (c >= 0xC2 && c <= 0xDF) {
            need = 1;
          } else if (c == 0xE0) {
            need = 2;
            minC = 0xA0;
          } else if ((c >= 0xE1 && c <= 0xEC) || c == 0xEE || c == 0xEF) {
            need = 2;
          } else if (c == 0xED) {
            need = 2;
            maxC = 0x9F;
          } else if (c == 0xF0) {
            need = 3;
            minC = 0x90;
          } else if (c >= 0xF1 && c <= 0xF3) {
            need = 3;
          } else if (c == 0xF4) {
            need = 3;
            maxC = 0x8F;
          } else {
            utf8 = false;
          }
        } else {
          if (c < minC || c > maxC) utf8 = false;
          got++;
          minC = 0x80;
          maxC = 0xBF;
          if (got == need) {
            need = 0;
            got = 0;
          }
        }
      }
    }
    seen += n;
    if ((seen & 0x7FFF) == 0) vTaskDelay(1);
  }
  if (need != 0) utf8 = false;

  if (utf8) {
    out.enc = Enc::Utf8;
    return out;
  }
  if ((bom[0] == 0xFF && bom[1] == 0xFE) || (nulAt > 0 && nul * 4 > nulAt)) {
    out.enc = Enc::Utf16Le;
    return out;
  }
  if (bom[0] == 0xFE && bom[1] == 0xFF) {
    out.enc = Enc::Utf16Be;
    return out;
  }

  // 只拿檔頭評分，整張對照表用完就放掉。
  constexpr size_t kSample = 8192;
  uint8_t sample[kSample];
  f.seek(0);
  const size_t sn = size < kSample ? size : kSample;
  if (!readFull(f, sample, sn)) return out;
  if (uint16_t* t = loadTable(kBig5Path, kBig5Count)) {
    out.big5 = scoreTable(sample, sn, t, true);
    releaseTable(t);
  }
  if (uint16_t* t = loadTable(kGbkPath, kGbkCount)) {
    out.gbk = scoreTable(sample, sn, t, false);
    releaseTable(t);
  }
  if (out.big5 == 0 && out.gbk == 0) return out;
  out.enc = out.big5 >= out.gbk ? Enc::Big5 : Enc::Gbk;
  return out;
}

bool writeUtf8(HalFile& out, uint32_t cp) {
  uint8_t b[4];
  const size_t n = encodeUtf8(cp, b);
  return out.write(b, n) == n;
}

bool transcode(const std::string& src, size_t size, const std::string& dst, Enc enc, const uint16_t* table) {
  HalFile in;
  HalFile out;
  if (!Storage.openFileForRead("TXT", src, in)) return false;
  if (!Storage.openFileForWrite("TXT", dst, out)) return false;

  constexpr size_t kChunk = 1024;
  uint8_t buf[kChunk];
  uint8_t hold[3];
  size_t holdN = 0;
  size_t seen = 0;
  const bool be = enc == Enc::Utf16Be;
  const bool utf16 = enc == Enc::Utf16Le || enc == Enc::Utf16Be;
  if (utf16 && size >= 2) {
    uint8_t bom[2];
    if (!readFull(in, bom, 2)) return false;
    const bool leBom = bom[0] == 0xFF && bom[1] == 0xFE;
    const bool beBom = bom[0] == 0xFE && bom[1] == 0xFF;
    if (leBom || beBom) {
      seen = 2;
    } else {
      hold[0] = bom[0];
      hold[1] = bom[1];
      holdN = 2;
    }
  }

  while (seen < size) {
    const size_t n = size - seen > kChunk ? kChunk : size - seen;
    if (!readFull(in, buf, n)) return false;
    uint8_t block[kChunk + 3];
    memcpy(block, hold, holdN);
    memcpy(block + holdN, buf, n);
    const size_t total = holdN + n;
    holdN = 0;
    size_t i = 0;
    if (utf16) {
      if ((total % 2) == 1) {
        hold[0] = block[total - 1];
        holdN = 1;
      }
      const size_t end = total - holdN;
      while (i + 1 < end) {
        const uint16_t cu = be ? static_cast<uint16_t>((block[i] << 8) | block[i + 1])
                               : static_cast<uint16_t>(block[i] | (block[i + 1] << 8));
        i += 2;
        uint32_t cp = cu;
        if (cu >= 0xD800 && cu <= 0xDBFF && i + 1 < end) {
          const uint16_t cu2 = be ? static_cast<uint16_t>((block[i] << 8) | block[i + 1])
                                  : static_cast<uint16_t>(block[i] | (block[i + 1] << 8));
          if (cu2 >= 0xDC00 && cu2 <= 0xDFFF) {
            cp = 0x10000 + (((cu - 0xD800) << 10) | (cu2 - 0xDC00));
            i += 2;
          }
        }
        if (!writeUtf8(out, cp)) return false;
      }
    } else {
      const bool big5 = enc == Enc::Big5;
      while (i < total) {
        if (block[i] < 0x80) {
          if (!writeUtf8(out, block[i])) return false;
          i++;
          continue;
        }
        if (i + 1 >= total) {
          hold[0] = block[i];
          holdN = 1;
          break;
        }
        const int idx = big5 ? big5Index(block[i], block[i + 1]) : gbkIndex(block[i], block[i + 1]);
        if (idx >= 0 && table && table[idx] != 0) {
          if (!writeUtf8(out, table[idx])) return false;
          i += 2;
        } else {
          if (!writeUtf8(out, 0xFFFD)) return false;
          i++;
        }
      }
    }
    seen += n;
    if ((seen & 0x7FFF) == 0) vTaskDelay(1);
  }
  out.flush();
  out.close();
  return true;
}

bool writeMeta(const std::string& path, uint32_t srcSize, uint32_t headHash) {
  HalFile f;
  if (!Storage.openFileForWrite("TXT", path, f)) return false;
  uint8_t b[12];
  auto put = [&](int o, uint32_t v) {
    b[o] = static_cast<uint8_t>(v);
    b[o + 1] = static_cast<uint8_t>(v >> 8);
    b[o + 2] = static_cast<uint8_t>(v >> 16);
    b[o + 3] = static_cast<uint8_t>(v >> 24);
  };
  put(0, kMetaMagic);
  put(4, srcSize);
  put(8, headHash);
  return f.write(b, sizeof(b)) == sizeof(b);
}

bool metaMatches(const std::string& path, uint32_t srcSize, uint32_t headHash) {
  HalFile f;
  if (!Storage.openFileForRead("TXT", path, f)) return false;
  uint8_t b[12];
  if (!readFull(f, b, sizeof(b))) return false;
  auto get = [&](int o) {
    return static_cast<uint32_t>(b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24));
  };
  return get(0) == kMetaMagic && get(4) == srcSize && get(8) == headHash;
}

uint32_t hashHead(const std::string& path, size_t size) {
  HalFile f;
  if (!Storage.openFileForRead("TXT", path, f)) return 0;
  uint8_t buf[1024];
  size_t left = size < 8192 ? size : 8192;
  uint32_t h = 2166136261u;
  while (left) {
    const size_t n = left < sizeof(buf) ? left : sizeof(buf);
    if (!readFull(f, buf, n)) return 0;
    h = fnv(buf, n, h);
    left -= n;
  }
  return h;
}

}  // namespace

bool txtPrepareReadable(const std::string& sourcePath, const std::string& cacheDir, size_t sourceSize,
                        std::string& contentPath, size_t& contentSize) {
  if (sourceSize == 0) return false;
  const std::string utf8Path = cacheDir + "/utf8.txt";
  const std::string metaPath = cacheDir + "/utf8.meta";
  const uint32_t head = hashHead(sourcePath, sourceSize);
  if (Storage.exists(utf8Path.c_str()) && metaMatches(metaPath, static_cast<uint32_t>(sourceSize), head)) {
    HalFile f;
    if (Storage.openFileForRead("TXT", utf8Path, f) && f.size() > 0) {
      contentPath = utf8Path;
      contentSize = f.size();
      LOG_DBG("TXT", "using cached utf8 (%zu bytes)", contentSize);
      return true;
    }
  }

  const Probe probe = probeFile(sourcePath, sourceSize);
  if (probe.enc == Enc::Utf8 || probe.enc == Enc::Unknown) {
    if (probe.enc == Enc::Unknown) LOG_ERR("TXT", "txt encoding not recognized");
    return false;
  }

  uint16_t* table = nullptr;
  if (probe.enc == Enc::Big5) table = loadTable(kBig5Path, kBig5Count);
  if (probe.enc == Enc::Gbk) table = loadTable(kGbkPath, kGbkCount);
  if ((probe.enc == Enc::Big5 || probe.enc == Enc::Gbk) && !table) {
    LOG_ERR("TXT", "encoding table missing");
    return false;
  }

  const std::string tmp = utf8Path + ".tmp";
  const bool ok = transcode(sourcePath, sourceSize, tmp, probe.enc, table);
  releaseTable(table);
  if (!ok) {
    Storage.remove(tmp.c_str());
    LOG_ERR("TXT", "failed to transcode txt");
    return false;
  }
  Storage.remove(utf8Path.c_str());
  if (!Storage.rename(tmp.c_str(), utf8Path.c_str())) return false;
  if (!writeMeta(metaPath, static_cast<uint32_t>(sourceSize), head)) return false;

  HalFile f;
  if (!Storage.openFileForRead("TXT", utf8Path, f)) return false;
  contentPath = utf8Path;
  contentSize = f.size();
  LOG_DBG("TXT", "transcoded txt -> utf8 (%zu bytes)", contentSize);
  return true;
}

#include "EncodingTables.inc"
