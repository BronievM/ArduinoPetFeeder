#pragma once
#include "Arduino.h"
struct UpdateStub {
  std::vector<uint8_t> data;
  bool begun = false, aborted = false, ended = false, failBegin = false, failWrite = false, failEnd = false;
  size_t total = 0;
  bool begin(size_t s) { if (failBegin) return false; begun = true; total = s; data.clear(); return true; }
  size_t write(uint8_t* b, size_t n) { if (failWrite) return 0; data.insert(data.end(), b, b + n); return n; }
  bool end(bool) { if (failEnd || data.size() != total) return false; ended = true; return true; }
  bool isFinished() { return ended; }
  void abort() { aborted = true; begun = false; }
  const char* errorString() { return "ERR"; }
  void reset() { *this = UpdateStub(); }
};
inline UpdateStub Update;
