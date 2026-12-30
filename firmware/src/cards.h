// NFC cards and tags held to the top of its head (the StackChan body's ST25R3916 reader): each
// card can be given something to do on the Flash Bot page (ask Flash something, start a timer, press
// a button on a remote, change its lights, send it to sleep...). A new card is remembered as it is
// first tapped, for naming there.
#pragma once
#include <Arduino.h>

namespace Cards {
// True if the reader answers.
bool begin();
bool ok();
// Every frame (it looks a few times a second): a card newly held to it gives true, its UID
// ("04:A1:5C:2B:7F:61:80") and its kind ("NTAG 215"...). The same card again only after it was
// taken away.
// WORDS: also what is written on it (its first text or web address), read only when WORDS isn't nullptr.
bool tapped(String& uid, String& kind, String* words = nullptr);
// WORDS (or a web address) for the next tag held to it, until UNTIL (millis); wrote() is 1 once it took, -1 when the
// time ran out or the tag wouldn't, 0 while it waits.
void write(const String& words, uint32_t until);
int wrote();
// Bytes to the tag held there and back: how many came, 0 for none.
int transfer(const uint8_t* out, size_t n, uint8_t* in, size_t room, uint32_t ms);
void leave(bool on);  // left alone: a behavior has the reader
}  // namespace Cards
