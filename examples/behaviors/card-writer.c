// Writes a web address or words onto an NFC tag: set them on the page, press Run, and hold the tag to its head.
#include "flashbot.h"

void on_run(const char *words) {
  char what[200];
  bot_option_words("Write this", "https://example.com", what, sizeof what);
  bot_show("Hold a tag to my head", *words ? words : what);
  bot_lights(BOT_SPIN, 0x8fb4ff, 20);
  int did = bot_tag_write(*words ? words : what, 20);
  bot_lights(BOT_FLASH, did ? 0x62c073 : 0xe5484d, 1);
  bot_card(did ? "done" : "warn", did ? "Written" : "Not written", did ? "Tap it with a phone to try it." : "No tag took it.");
}

void on_tag(const char *number, const char *kind, const char *words) { bot_log("%s: %s", kind, *words ? words : "nothing on it"); }
