// Shows the code of any remote control pressed at it, and Run sends the last one back.
#include "flashbot.h"

static char last[1200];

void on_remote(const char *name, const char *code) {
  snprintf(last, sizeof last, "%s", code);
  bot_save_words("last", last);
  bot_show(*name ? name : "A button", strncmp(code, "RAW", 3) ? code : "One of no kind I know: I can still send it back.");
  bot_log("%.80s", code);
}

void on_run(const char *words) {
  if (!*last) bot_load_words("last", last, sizeof last);
  if (*last && bot_ir_send(last)) bot_lights(BOT_FLASH, 0xff3b30, 0.5);
}
