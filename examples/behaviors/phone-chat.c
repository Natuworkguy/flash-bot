// Says what a phone sends it over Bluetooth, from any app with a serial terminal. Uses Bluetooth.
#include "flashbot.h"

void on_start(void) {
  char name[32];
  bot_option_words("Name", "Flash Bot", name, sizeof name);
  if (!bot_bluetooth_serve(name)) bot_stop("There isn't enough memory for Bluetooth: turn another behavior off.");
}

void on_bluetooth_words(const char *words) {
  bot_log("%s", words);
  bot_bluetooth_send(bot_say(words) ? "ok\n" : "busy\n");
}
