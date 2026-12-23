#include "viewer.h"

#include <WiFi.h>

#include "eyes.h"
#include "ota.h"

namespace {
WiFiServer server(Viewer::PORT);
bool boxesWanted = false;
String pictureKey;
uint32_t pictureAskedAt = 0;
constexpr size_t PICTURE_ROOM = 64 * 1024;
uint8_t* pictureBuf = nullptr;
volatile size_t pictureLen = 0;
volatile bool pictureReady = false;

String keyOf(const String& request) {
  int at = request.indexOf("k=");
  if (at < 0) return "";
  String key = request.substring(at + 2);
  int end = key.indexOf(' ');
  if (end >= 0) key = key.substring(0, end);
  end = key.indexOf('&');
  if (end >= 0) key = key.substring(0, end);
  return key;
}

// A picture for its face: the body, up to 64 KB, kept for the main loop to draw.
void takePicture(WiFiClient& client, const String& request, size_t length) {
  bool ok = pictureKey.length() && keyOf(request) == pictureKey && millis() - pictureAskedAt < 15000 &&
            length > 0 && length <= PICTURE_ROOM && !pictureReady;
  if (ok && !pictureBuf) pictureBuf = (uint8_t*)ps_malloc(PICTURE_ROOM);
  if (!ok || !pictureBuf) {
    client.print("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    return;
  }
  pictureKey = "";  // one picture per key
  size_t got = 0;
  for (uint32_t since = millis(); got < length && client.connected() && millis() - since < 5000;) {
    int n = client.read(pictureBuf + got, length - got);
    if (n > 0) {
      got += n;
      since = millis();
    } else {
      delay(5);
    }
  }
  if (got != length) {
    client.print("HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    return;
  }
  pictureLen = got;
  pictureReady = true;
  client.print("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
}
constexpr uint32_t UNWATCHED = 20000;  // let go if nobody picks it up this long

// Two kinds of watcher, each with a key of its own: the Flash Bot page's live view (a person
// looking: its red light shows), and the face finder on the computer.
struct Watcher {
  String key;
  volatile bool on = false, streaming = false;
  uint32_t allowedAt = 0;
};
Watcher page, finder;

bool keyFits(const Watcher& w, const String& request) { return w.on && w.key.length() && keyOf(request) == w.key; }

void updateCamera() {
  Camera::share(page.on, boxesWanted);
  Camera::track(finder.on);
}

// One stream of pictures, on a task of its own so the page and the computer can both watch.
struct Stream {
  WiFiClient* client;
  Watcher* who;
  String key;
};

void streamTask(void* arg) {
  Stream* s = (Stream*)arg;
  WiFiClient& client = *s->client;
  client.print("HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=frame\r\n"
               "Cache-Control: no-store\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n");
  uint8_t* jpeg = (uint8_t*)ps_malloc(48 * 1024);
  uint32_t seq = 0;
  s->who->streaming = true;
  while (jpeg && client.connected() && s->who->on && s->who->key == s->key) {
    float yaw = 0;
    bool still = false;
    size_t n = Camera::latest(jpeg, 48 * 1024, seq, &yaw, &still);
    if (!n) {
      delay(15);
      continue;
    }
    client.printf("--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nX-Head: %.1f %d\r\n\r\n", (unsigned)n,
                  yaw, still ? 1 : 0);
    if (client.write(jpeg, n) != n) break;
    client.print("\r\n");
  }
  if (s->who->key == s->key) {
    s->who->streaming = false;
    s->who->allowedAt = millis();  // it may come back for it (a reload)
  }
  free(jpeg);
  client.stop();
  delete s->client;
  delete s;
  vTaskDelete(nullptr);
}

void serve(WiFiClient& client) {
  String request = client.readStringUntil('\n');
  size_t length = 0;
  while (client.connected()) {  // the headers: only the length of a body is wanted
    String h = client.readStringUntil('\n');
    if (h.length() <= 1) break;
    h.toLowerCase();
    if (h.startsWith("content-length:")) length = h.substring(15).toInt();
  }
  if (request.startsWith("POST /update")) {
    client.setTimeout(15);
    Ota::receive(client, request, length);
    client.stop();
    return;
  }
  if (request.startsWith("POST /show")) {
    takePicture(client, request, length);
    client.stop();
    return;
  }
  bool forPage = request.startsWith("GET /stream") || request.startsWith("GET /snap");
  bool forFinder = request.startsWith("GET /track");
  Watcher* who = forFinder ? &finder : forPage ? &page : nullptr;
  // The request can get here before the key Flash passed on: waited for, a moment.
  for (uint32_t waited = millis(); who && !keyFits(*who, request) && millis() - waited < 3000;) delay(50);
  if (!who || !keyFits(*who, request)) {
    client.print("HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    client.stop();
    return;
  }
  if (request.startsWith("GET /snap")) {
    // One picture, for Flash to see (its robot tool): the next one the camera makes.
    static uint8_t* snapBuf = (uint8_t*)ps_malloc(48 * 1024);
    uint32_t seq = 0;
    size_t n = 0;
    Camera::latest(snapBuf, 48 * 1024, seq);  // what is there already is older than asked for
    for (uint32_t waited = millis(); snapBuf && millis() - waited < 3000 && !(n = Camera::latest(snapBuf, 48 * 1024, seq));) delay(20);
    if (!n) client.print("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    else {
      client.printf("HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", (unsigned)n);
      client.write(snapBuf, n);
    }
    client.stop();
    return;
  }
  if (who->streaming) {
    // One stream each: a second from the same watcher (a reload racing the old one) waits its turn.
    client.print("HTTP/1.1 503 Service Unavailable\r\nRetry-After: 1\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    client.stop();
    return;
  }
  Stream* s = new Stream{new WiFiClient(client), who, who->key};
  who->streaming = true;
  if (xTaskCreatePinnedToCore(streamTask, "stream", 6144, s, 1, nullptr, 0) != pdPASS) {
    who->streaming = false;
    s->client->stop();
    delete s->client;
    delete s;
  }
}

void viewerTask(void*) {
  server.begin();
  for (;;) {
    // Asked for and never picked up (the page closed, the finder stopped): let go.
    if (page.on && !page.streaming && millis() - page.allowedAt > UNWATCHED) Viewer::stop();
    if (finder.on && !finder.streaming && millis() - finder.allowedAt > UNWATCHED) Viewer::stopTracking();
    WiFiClient client = server.available();
    if (client) {
      client.setTimeout(2);
      serve(client);
    }
    delay(20);
  }
}
}  // namespace

namespace Viewer {
void begin() { xTaskCreatePinnedToCore(viewerTask, "viewer", 6144, nullptr, 1, nullptr, 0); }

void allow(const String& key, bool boxes) {
  if (key.length() < 8) return;
  page.key = key;
  page.allowedAt = millis();
  page.on = true;
  boxesWanted = boxes;
  updateCamera();
}

void stop() {
  page.on = false;
  page.key = "";
  updateCamera();
}

void allowTracking(const String& key) {
  if (key.length() < 8) return;
  if (finder.on && finder.key == key) {
    finder.allowedAt = millis();
    return;
  }
  finder.key = key;
  finder.allowedAt = millis();
  finder.on = true;
  updateCamera();
}

void stopTracking() {
  finder.on = false;
  finder.key = "";
  updateCamera();
}

bool watching() { return page.on; }
bool tracking() { return finder.on; }

void expectPicture(const String& key) {
  if (key.length() < 8) return;
  pictureKey = key;
  pictureAskedAt = millis();
}

bool picture(const uint8_t*& buf, size_t& n) {
  static bool handed = false;
  if (handed) {  // the last one is drawn: room for the next
    handed = false;
    pictureReady = false;
  }
  if (!pictureReady) return false;
  buf = pictureBuf;
  n = pictureLen;
  handed = true;
  return true;
}
}  // namespace Viewer
