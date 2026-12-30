#pragma once
#include <unistd.h>

#include <cstdio>
[[noreturn]] inline void esp_restart() {
  printf("restarted\n");
  fflush(stdout);
  _exit(0);
}
