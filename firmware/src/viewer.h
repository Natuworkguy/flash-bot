// Flash Bot's live view: what its camera sees, streamed to the Flash Bot page in Flash while
// that page asks for it. Only with the key the page handed it for this viewing; stopped when the
// page stops or goes, and the pictures are never saved, here or anywhere.
#pragma once
#include <Arduino.h>

namespace Viewer {
constexpr int PORT = 81;
void begin();
// The page wants to watch, with KEY (the stream needs it), boxes round people or not.
void allow(const String& key, bool boxes);
void stop();
bool watching();
// The face finder on the computer wants the pictures, with KEY: GET /track?k=KEY, a stream like
// the page's. Asked again with the same key, it keeps it going.
void allowTracking(const String& key);
void stopTracking();
bool tracking();
// Flash will send one picture for its face, with KEY: POST /show?k=KEY, a JPEG.
void expectPicture(const String& key);
// That picture, once it is here: true, and BUF / N hold it until the next call.
bool picture(const uint8_t*& buf, size_t& n);
}  // namespace Viewer
