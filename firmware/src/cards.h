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
bool tapped(String& uid, String& kind);
}  // namespace Cards
