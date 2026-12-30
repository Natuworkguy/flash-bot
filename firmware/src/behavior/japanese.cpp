// The Japanese font, close to a megabyte: built in only when a behavior names BOT_JAPANESE (firmware/behaviors.py leaves
// this file out otherwise).
#include <M5Unified.h>

const lgfx::IFont* japaneseFont(int size) {
  if (size < 14) return &fonts::lgfxJapanGothic_12;
  if (size < 20) return &fonts::lgfxJapanGothic_16;
  return size < 28 ? &fonts::lgfxJapanGothic_24 : &fonts::lgfxJapanGothic_32;
}
