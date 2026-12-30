#include "eyes.h"

#include <M5Unified.h>
#include <esp_camera.h>
#include <esp_log.h>
#include <img_converters.h>

// Espressif's face detector (the one in their camera examples), part of the board's software on
// chips with PSRAM: two small networks, one proposing faces and one checking them. Far better
// than looking for skin colour, which took a desk or an arm for you.
#if __has_include("human_face_detect_msr01.hpp") && defined(BOARD_HAS_PSRAM)
#include "human_face_detect_mnp01.hpp"
#include "human_face_detect_msr01.hpp"
#define HAS_FACE_MODEL 1
#endif

namespace {
bool ready = false;
camera_config_t config{};
SemaphoreHandle_t camLock = nullptr;  // held while a picture is taken, and while paused
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
float seenX = 0, seenY = 0;
uint32_t seenAt = 0, frames = 0;
bool ever = false;
volatile float rate = 0;  // pictures a second, lately

// The live view, for the page and for the computer's face finder.
volatile bool sharingOn = false, boxesOn = false, pageOn = false, trackOn = false;
// The last faces from the computer: when (millis), and whether they're recent enough to use.
volatile uint32_t externalAt = 0;
constexpr uint32_t EXTERNAL_FRESH = 800;
bool externalFresh() { return externalAt && millis() - externalAt < EXTERNAL_FRESH; }

// Low light. Its night setting: its camera aims for a brighter picture and may expose longer and
// turn its gain up (grainier, slower, but faces show). Off (as it starts), on, or by itself
// ("Night camera" in Flash, or Flash's robot tool): by itself, it goes on only after its pictures
// have been dark for a while (NIGHT_SAMPLES looks, 2 s apart), and off once light for as long, so
// a hand over it or a passing shadow doesn't switch it. Off puts back exactly what its camera had.
volatile int lightLevel = -1;
volatile bool nightOn = false;
volatile int nightMode = 0;  // 0 off, 1 on, 2 by itself
constexpr int NIGHT_BELOW = 40, DAY_ABOVE = 110, NIGHT_SAMPLES = 4;
// The camera's own values from before the night setting first touched them, to put back.
int dayTarget = -1, dayLevels = -1;

int brightness(camera_fb_t* fb) {
  // Every 37th pixel: plenty for an average, and quick. RGB565, high byte first.
  const size_t n = fb->width * fb->height;
  uint32_t sum = 0, count = 0;
  for (size_t i = 0; i < n; i += 37) {
    uint16_t v = fb->buf[i * 2] << 8 | fb->buf[i * 2 + 1];
    int r = (v >> 11) << 3, g = ((v >> 5) & 63) << 2, b = (v & 31) << 3;
    sum += (r * 77 + g * 150 + b * 29) >> 8;
    count++;
  }
  return count ? sum / count : 0;
}

void setNight(bool on) {
  sensor_t* s = esp_camera_sensor_get();
  if (!s) return;
  // Each only where its sensor has it: the CoreS3's camera (GC0308) has few of these.
  if (s->set_gain_ctrl) s->set_gain_ctrl(s, 1);
  if (s->set_exposure_ctrl) s->set_exposure_ctrl(s, 1);
  if (s->set_gainceiling) s->set_gainceiling(s, on ? GAINCEILING_32X : GAINCEILING_8X);
  if (s->set_ae_level) s->set_ae_level(s, on ? 2 : 0);
  if (s->set_aec2) s->set_aec2(s, on ? 1 : 0);
  if (s->id.PID == 0x9b && s->set_reg && s->get_reg) {
    // The GC0308 itself: its exposure aims at a brighter picture (0xd3, the target brightness),
    // and may take its longest exposures (0xec, which of its exposure levels it may go up to).
    s->set_reg(s, 0xfe, 0xff, 0x00);  // its first page of settings
    if (dayTarget < 0) {
      dayTarget = s->get_reg(s, 0xd3, 0xff);
      dayLevels = s->get_reg(s, 0xec, 0xff);
    }
    if (on) {
      s->set_reg(s, 0xd3, 0xff, 0x60);
      s->set_reg(s, 0xec, 0x30, 0x30);
    } else if (dayTarget >= 0) {
      s->set_reg(s, 0xd3, 0xff, dayTarget);
      s->set_reg(s, 0xec, 0xff, dayLevels);
    }
  }
  nightOn = on;
}
SemaphoreHandle_t jpegLock = nullptr;
uint8_t* jpegBuf = nullptr;
size_t jpegLen = 0;
uint32_t jpegSeq = 0;
constexpr size_t JPEG_ROOM = 48 * 1024;
// The box round the face it is following, in pixels; -1 when none. And the other faces it sees.
int boxX0 = -1, boxY0, boxX1, boxY1;
constexpr int MOST_FACES = 4;
int others[MOST_FACES][4], otherCount = 0;

void line(camera_fb_t* fb, int x0, int y0, int x1, int y1) {
  // Two pixels thick, in the accent orange (RGB565, high byte first).
  const uint16_t c = ((0xd9 & 0xF8) << 8) | ((0x77 & 0xFC) << 3) | (0x57 >> 3);
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++) {
      if (x < 0 || y < 0 || x >= (int)fb->width || y >= (int)fb->height) continue;
      fb->buf[(y * fb->width + x) * 2] = c >> 8;
      fb->buf[(y * fb->width + x) * 2 + 1] = c & 0xFF;
    }
}

void outline(camera_fb_t* fb, int x0, int y0, int x1, int y1) {
  line(fb, x0, y0, x1, y0 + 1);
  line(fb, x0, y1 - 1, x1, y1);
  line(fb, x0, y0, x0 + 1, y1);
  line(fb, x1 - 1, y0, x1, y1);
}

// A box round every face it sees (each person), the one it follows among them.
void box(camera_fb_t* fb) {
  for (int i = 0; i < otherCount; i++) outline(fb, others[i][0], others[i][1], others[i][2], others[i][3]);
  if (boxX0 >= 0) outline(fb, boxX0, boxY0, boxX1, boxY1);
}

// Where the head points, and when it last moved. A picture is up to a fifth of a second old when it gets here, and
// the servos lag what they are told a little: still means still for longer than both.
volatile float headYaw = 0, jpegYaw = 0;
volatile uint32_t headMovedAt = 0;
volatile bool jpegStill = false;
constexpr uint32_t HEAD_SETTLES_MS = 450;

void shareFrame(camera_fb_t* fb) {
  if (boxesOn) box(fb);
  uint8_t* out = nullptr;
  size_t len = 0;
  if (!frame2jpg(fb, 70, &out, &len)) return;
  if (len <= JPEG_ROOM && xSemaphoreTake(jpegLock, pdMS_TO_TICKS(50)) == pdTRUE) {
    memcpy(jpegBuf, out, len);
    jpegLen = len;
    jpegYaw = headYaw;
    jpegStill = millis() - headMovedAt > HEAD_SETTLES_MS;
    jpegSeq++;
    xSemaphoreGive(jpegLock);
  }
  free(out);
}

// Its own screen's view (previewOn): the screen's size, high byte first like the camera's, mirrored
// so it is like a mirror to you, and dimmed so what is drawn over it reads. Two, swapped when one
// is done, so drawing never sees half a picture.
volatile bool previewWanted = false;
uint8_t* previewBuf[2] = {nullptr, nullptr};
volatile int previewReady = -1;  // which is the latest whole one, or -1
volatile uint32_t previewSeq = 0;
int previewW = 0, previewH = 0;  // the camera picture's size, for its boxes

void keepPreview(camera_fb_t* fb) {
  if (!previewBuf[0]) {
    previewBuf[0] = (uint8_t*)ps_malloc(320 * 240 * 2);
    previewBuf[1] = (uint8_t*)ps_malloc(320 * 240 * 2);
    if (!previewBuf[0] || !previewBuf[1]) {
      free(previewBuf[0]);
      free(previewBuf[1]);
      previewBuf[0] = previewBuf[1] = nullptr;
      previewWanted = false;
      return;
    }
  }
  int into = previewReady == 0 ? 1 : 0;
  uint8_t* out = previewBuf[into];
  const int w = fb->width, h = fb->height;
  const uint8_t* px = fb->buf;
  static int16_t column[320];
  static int columnsFor = 0;
  if (columnsFor != w) {
    for (int x = 0; x < 320; x++) column[x] = (319 - x) * w / 320;  // mirrored
    columnsFor = w;
  }
  for (int y = 0; y < 240; y++) {
    const uint8_t* row = px + (y * h / 240) * w * 2;
    for (int x = 0; x < 320; x++) {
      uint16_t v = row[column[x] * 2] << 8 | row[column[x] * 2 + 1];
      // A little under half as bright: each channel shifted down one, less a touch.
      uint16_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
      r = r * 7 / 16, g = g * 7 / 16, b = b * 7 / 16;
      v = (r << 11) | (g << 5) | b;
      out[(y * 320 + x) * 2] = v >> 8;
      out[(y * 320 + x) * 2 + 1] = v & 0xFF;
    }
  }
  previewW = w, previewH = h;
  previewReady = into;
  previewSeq++;
}

// A behavior's view: the last picture kept whole, only while one looks.
constexpr uint32_t LOOKING_MS = 2000;
volatile uint32_t viewAskedAt = 0, viewSeq = 0;
SemaphoreHandle_t viewLock = nullptr;
uint16_t* viewBuf = nullptr;

void keepView(camera_fb_t* fb) {
  if (!viewBuf) viewBuf = (uint16_t*)ps_malloc(320 * 240 * 2);
  if (!viewBuf || xSemaphoreTake(viewLock, pdMS_TO_TICKS(20)) != pdTRUE) return;
  const uint16_t* px = (const uint16_t*)fb->buf;
  const int w = fb->width, h = fb->height;
  if (w == 320 && h == 240) {
    memcpy(viewBuf, px, 320 * 240 * 2);
  } else {
    for (int y = 0; y < 240; y++)
      for (int x = 0; x < 320; x++) viewBuf[y * 320 + x] = px[(y * h / 240) * w + x * w / 320];
  }
  viewSeq = viewSeq + 1;
  xSemaphoreGive(viewLock);
}

// The picture in 8 x 8 cells; a cell is skin when enough of it is.
constexpr int CELL = 8, GW = 160 / CELL, GH = 120 / CELL;

// Skin, and not a pale wooden desk or a white wall: warmer (more red over blue) than wood is,
// and not too dark or washed out. A light oak desk sits just under these; faces above them.
bool skin(uint16_t v) {
  int r = (v >> 11) << 3, g = ((v >> 5) & 0x3F) << 2, b = (v & 0x1F) << 3;
  float cb = 128 - 0.168736f * r - 0.331264f * g + 0.5f * b;
  float cr = 128 + 0.5f * r - 0.418688f * g - 0.081312f * b;
  return cr > 142 && cr < 178 && cb > 82 && cb < 126 && r > 70 && r > g + 12 && r - b > 45 && r < 252;
}

// Where it last saw you, in cells: a patch near there is likelier you than a new one.
float lastCol = -1, lastRow = -1;

// Where your face is in this picture. Not the middle of every skin-coloured pixel (a wooden
// desk, an arm), but the biggest patch of them, and the top of it: a face sits above its neck.
bool find(camera_fb_t* fb, float& x, float& y) {
  const int w = fb->width, h = fb->height;
  if (w != 160 || h != 120) return false;
  const uint8_t* px = fb->buf;
  uint8_t count[GH][GW] = {};
  for (int yy = 0; yy < h; yy += 2)
    for (int xx = 0; xx < w; xx += 2) {
      uint16_t v = px[(yy * w + xx) * 2] << 8 | px[(yy * w + xx) * 2 + 1];  // RGB565, high byte first
      if (skin(v)) count[yy / CELL][xx / CELL]++;
    }
  // Connected patches of skin cells (16 samples a cell; 6 or more is skin).
  int8_t label[GH][GW];
  memset(label, -1, sizeof label);
  int best = -1, bestSize = 0, labels = 0;
  float bestScore = 0;
  int sizes[120] = {};
  float rowSum[120] = {}, colSum[120] = {};
  int8_t stack[GW * GH][2];
  for (int r = 0; r < GH; r++)
    for (int c = 0; c < GW; c++) {
      if (count[r][c] < 6 || label[r][c] >= 0 || labels >= 120) continue;
      int size = 0, top = 0;
      stack[top][0] = r, stack[top][1] = c, top++;
      label[r][c] = labels;
      while (top) {
        top--;
        int rr = stack[top][0], cc = stack[top][1];
        size++;
        const int8_t near[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (auto& d : near) {
          int nr = rr + d[0], nc = cc + d[1];
          if (nr < 0 || nc < 0 || nr >= GH || nc >= GW || count[nr][nc] < 6 || label[nr][nc] >= 0) continue;
          label[nr][nc] = labels;
          stack[top][0] = nr, stack[top][1] = nc, top++;
        }
      }
      sizes[labels] = size;
      labels++;
    }
  // Each patch's middle, then its score: big, high in the picture (a face is above the desk; a
  // patch touching the bottom edge is likely the desk or an arm), and near where you just were.
  for (int r = 0; r < GH; r++)
    for (int c = 0; c < GW; c++)
      if (label[r][c] >= 0) rowSum[label[r][c]] += r, colSum[label[r][c]] += c;
  bool bottom[120] = {};
  for (int c = 0; c < GW; c++)
    if (label[GH - 1][c] >= 0) bottom[label[GH - 1][c]] = true;
  for (int i = 0; i < labels; i++) {
    if (sizes[i] < 3 || sizes[i] > GW * GH / 2) continue;  // too small, or most of the picture
    float row = rowSum[i] / sizes[i], col = colSum[i] / sizes[i];
    float score = sizes[i] * (1.6f - row / GH) * (bottom[i] ? 0.35f : 1);
    if (lastRow >= 0) {
      float d = sqrtf((row - lastRow) * (row - lastRow) + (col - lastCol) * (col - lastCol));
      score *= 1 + 1.5f * fmaxf(0, 1 - d / 5);
    }
    if (score > bestScore) bestScore = score, best = i, bestSize = sizes[i];
  }
  boxX0 = -1;
  if (best < 0 || bestSize < 3) {
    lastRow = lastCol = -1;
    return false;
  }
  // Its box, for the live view: the patch's top few rows (the face), as wide as they are.
  {
    int r0 = GH, r1 = -1, c0 = GW, c1 = -1;
    for (int r = 0; r < GH; r++)
      for (int c = 0; c < GW; c++)
        if (label[r][c] == best) r0 = min(r0, r), r1 = max(r1, r), c0 = min(c0, c), c1 = max(c1, c);
    r1 = min(r1, r0 + 5);
    boxX0 = c0 * CELL, boxX1 = (c1 + 1) * CELL - 1, boxY0 = r0 * CELL, boxY1 = (r1 + 1) * CELL - 1;
  }
  lastRow = rowSum[best] / bestSize;
  lastCol = colSum[best] / bestSize;
  int topRow = GH;
  for (int r = 0; r < GH && topRow == GH; r++)
    for (int c = 0; c < GW; c++)
      if (label[r][c] == best) { topRow = r; break; }
  float sx = 0, sy = 0, n = 0;
  for (int r = topRow; r < GH && r <= topRow + 4; r++)
    for (int c = 0; c < GW; c++)
      if (label[r][c] == best) {
        sx += (c + 0.5f) * count[r][c];
        sy += (r + 0.5f) * count[r][c];
        n += count[r][c];
      }
  if (n <= 0) return false;
  // Mirrored: the camera faces you.
  x = -((sx / n) / GW * 2 - 1);
  y = (sy / n) / GH * 2 - 1;
  return true;
}

#ifdef HAS_FACE_MODEL
// The faces in this picture, by the model; the one to follow is the nearest to where it last
// followed someone (so it doesn't hop between two people), else the biggest.
float lastFaceX = -1, lastFaceY = -1;
bool findFace(camera_fb_t* fb, float& x, float& y) {
  // The numbers Espressif's example uses with these two models.
  static HumanFaceDetectMSR01 propose(0.1F, 0.5F, 10, 0.2F);
  static HumanFaceDetectMNP01 check(0.5F, 0.3F, 5);
  const int w = fb->width, h = fb->height;
  std::list<dl::detect::result_t>& candidates = propose.infer((uint16_t*)fb->buf, {h, w, 3});
  std::list<dl::detect::result_t>& faces = check.infer((uint16_t*)fb->buf, {h, w, 3}, candidates);
  boxX0 = -1;
  otherCount = 0;
  const dl::detect::result_t* best = nullptr;
  float bestScore = -1;
  for (auto& f : faces) {
    if (f.box.size() < 4) continue;
    float cx = (f.box[0] + f.box[2]) / 2.0f, cy = (f.box[1] + f.box[3]) / 2.0f;
    float size = float(f.box[2] - f.box[0]) * float(f.box[3] - f.box[1]);
    float score = size;
    if (lastFaceX >= 0) {
      float d = hypotf(cx - lastFaceX, cy - lastFaceY) / w;
      score *= 1 + 4 * fmaxf(0, 0.3f - d);
    }
    if (score > bestScore) bestScore = score, best = &f;
  }
  for (auto& f : faces)
    if (&f != best && f.box.size() >= 4 && otherCount < MOST_FACES) {
      for (int k = 0; k < 4; k++) others[otherCount][k] = f.box[k];
      otherCount++;
    }
  if (!best) {
    lastFaceX = lastFaceY = -1;
    return false;
  }
  boxX0 = best->box[0], boxY0 = best->box[1], boxX1 = best->box[2], boxY1 = best->box[3];
  lastFaceX = (boxX0 + boxX1) / 2.0f;
  lastFaceY = (boxY0 + boxY1) / 2.0f;
  // Mirrored: the camera faces you.
  x = -(lastFaceX / w * 2 - 1);
  y = lastFaceY / h * 2 - 1;
  return true;
}
#endif

void lookTask(void*) {
  for (;;) {
    xSemaphoreTake(camLock, portMAX_DELAY);
    camera_fb_t* fb = ready ? esp_camera_fb_get() : nullptr;
    if (fb) {
      static uint32_t counted = 0, since = millis();
      counted++;
      if (millis() - since >= 2000) {
        rate = counted * 1000.0f / (millis() - since);
        counted = 0;
        since = millis();
      }
    }
    if (!fb) {
      xSemaphoreGive(camLock);
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    static uint32_t litAt = 0;
    if (millis() - litAt > 2000) {
      litAt = millis();
      lightLevel = brightness(fb);
      static int darkFor = 0, lightFor = 0;
      darkFor = lightLevel < NIGHT_BELOW ? darkFor + 1 : 0;
      lightFor = lightLevel > DAY_ABOVE ? lightFor + 1 : 0;
      bool want = nightMode == 1 || (nightMode == 2 && (nightOn ? lightFor < NIGHT_SAMPLES : darkFor >= NIGHT_SAMPLES));
      if (want != nightOn) {
        setNight(want);
        darkFor = lightFor = 0;
      }
    }
    float x = 0, y = 0;
    bool got = false;
    if (externalFresh()) {
      // The computer is finding faces in these pictures: it says where (external()).
    } else {
#ifdef HAS_FACE_MODEL
      got = findFace(fb, x, y);
#else
      otherCount = 0;
      got = find(fb, x, y);
#endif
      if (!got) boxX0 = -1;
    }
    // About six a second for the live view; with the computer finding faces in them, about
    // eleven, so following you keeps up (its own detector is off then, which leaves the time).
    static uint32_t sharedAt = 0;
    if (sharingOn && millis() - sharedAt >= (trackOn ? 90u : 160u)) {
      sharedAt = millis();
      shareFrame(fb);
    }
    // Its own screen's view: about twelve a second is smooth enough under the face ring.
    static uint32_t previewAt = 0;
    if (previewWanted && millis() - previewAt >= 80) {
      previewAt = millis();
      keepPreview(fb);
    }
    static uint32_t viewedAt = 0;
    if (viewAskedAt && millis() - viewAskedAt < LOOKING_MS && millis() - viewedAt >= 60) {
      viewedAt = millis();
      keepView(fb);
    }
    esp_camera_fb_return(fb);
    xSemaphoreGive(camLock);
    if (got) {
      portENTER_CRITICAL(&lock);
      seenX = x, seenY = y, seenAt = millis(), frames++, ever = true;
      portEXIT_CRITICAL(&lock);
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
}  // namespace

namespace Camera {
bool begin() {
  // The CoreS3's camera (GC0308), wired as on the board; its control bus shares the internal I2C.
  camera_config_t c{};
  c.pin_pwdn = -1;
  c.pin_reset = -1;
  c.pin_xclk = -1;
  c.pin_sccb_sda = 12;
  c.pin_sccb_scl = 11;
  c.pin_d7 = 47;
  c.pin_d6 = 48;
  c.pin_d5 = 16;
  c.pin_d4 = 15;
  c.pin_d3 = 42;
  c.pin_d2 = 41;
  c.pin_d1 = 40;
  c.pin_d0 = 39;
  c.pin_vsync = 46;
  c.pin_href = 38;
  c.pin_pclk = 45;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_RGB565;
#ifdef HAS_FACE_MODEL
  c.frame_size = FRAMESIZE_QVGA;  // 320 x 240: what the face model is made for
#else
  c.frame_size = FRAMESIZE_QQVGA;  // 160 x 120 is plenty to find skin
#endif
  c.fb_count = 2;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_LATEST;
  c.sccb_i2c_port = -1;
  M5.In_I2C.release();
  // The camera driver's own task has 2 KB of stack, and printing a message takes more: a picture
  // that came short ("FB-SIZE", "FB-OVF", when the chip is busy) made it print one, overran its
  // stack, and crashed the robot ("cam_task"). Its messages are off: the level is checked before
  // anything is printed. A short picture is simply dropped.
  for (const char* tag : {"cam_hal", "camera", "gc0308", "ll_cam", "sccb", "esp_camera"}) esp_log_level_set(tag, ESP_LOG_NONE);
  ready = esp_camera_init(&c) == ESP_OK;
  config = c;
  camLock = xSemaphoreCreateMutex();
  jpegLock = xSemaphoreCreateMutex();
  viewLock = xSemaphoreCreateMutex();
  jpegBuf = (uint8_t*)ps_malloc(JPEG_ROOM);
  if (ready) xTaskCreatePinnedToCore(lookTask, "look", 16384, nullptr, 1, nullptr, 1);
  return ready;
}

void pause() {
  if (!camLock) return;
  xSemaphoreTake(camLock, portMAX_DELAY);
  if (ready) esp_camera_deinit();
}

void resume() {
  if (!camLock) return;
  if (ready) ready = esp_camera_init(&config) == ESP_OK;
  xSemaphoreGive(camLock);
}

void share(bool on, bool boxes) {
  boxesOn = boxes;
  pageOn = on;
  sharingOn = (pageOn || trackOn) && ready && jpegBuf;
  if (!sharingOn && jpegLock && xSemaphoreTake(jpegLock, portMAX_DELAY) == pdTRUE) {
    jpegLen = 0;  // nothing of it kept once nobody is watching
    xSemaphoreGive(jpegLock);
  }
}

bool sharing() { return sharingOn; }

void previewOn(bool on) {
  if (on == previewWanted) return;
  previewWanted = on && ready;
  if (!on) previewReady = -1;  // the last of it is not shown again later
}

bool preview(M5Canvas& c, uint16_t accent) {
  int which = previewReady;
  if (!previewWanted || which < 0 || !previewBuf[which]) return false;
  c.pushImage(0, 0, 320, 240, (const lgfx::swap565_t*)previewBuf[which]);
  // The boxes, mirrored as the picture is, from the camera's pixels to the screen's.
  if (previewW <= 0 || previewH <= 0) return true;
  float kx = 320.0f / previewW, ky = 240.0f / previewH;
  auto frame = [&](int x0, int y0, int x1, int y1, uint16_t colour) {
    int sx0 = 320 - x1 * kx, sx1 = 320 - x0 * kx, sy0 = y0 * ky, sy1 = y1 * ky;
    if (sx1 - sx0 < 8 || sy1 - sy0 < 8) return;
    c.drawRoundRect(sx0, sy0, sx1 - sx0, sy1 - sy0, 8, colour);
    c.drawRoundRect(sx0 + 1, sy0 + 1, sx1 - sx0 - 2, sy1 - sy0 - 2, 7, colour);
  };
  const uint16_t other = 0x9CD3;  // a soft grey: the others it sees
  int n = otherCount;
  for (int i = 0; i < n && i < MOST_FACES; i++) frame(others[i][0], others[i][1], others[i][2], others[i][3], other);
  if (boxX0 >= 0) frame(boxX0, boxY0, boxX1, boxY1, accent);
  return true;
}

void track(bool on) {
  trackOn = on;
  sharingOn = (pageOn || trackOn) && ready && jpegBuf;
  if (!on) externalAt = 0;
}

void external(int w, int h, const int (*boxes)[4], int n, int prefer) {
  if (w <= 0 || h <= 0) return;
  // The one to follow: nearest to the one it followed last (so it doesn't hop between two
  // people), else the biggest. As its own detector does.
  static float lastX = -1, lastY = -1;
  int best = -1;
  float bestScore = -1;
  for (int i = 0; i < n; i++) {
    float cx = (boxes[i][0] + boxes[i][2]) / 2.0f, cy = (boxes[i][1] + boxes[i][3]) / 2.0f;
    float score = float(boxes[i][2] - boxes[i][0]) * float(boxes[i][3] - boxes[i][1]);
    if (lastX >= 0) score *= 1 + 4 * fmaxf(0, 0.3f - hypotf(cx - lastX, cy - lastY) / w);
    if (score > bestScore) bestScore = score, best = i;
  }
  // Its owner in view: the one it follows, whoever else is there.
  if (prefer >= 0 && prefer < n) best = prefer;
  otherCount = 0;
  for (int i = 0; i < n && otherCount < MOST_FACES; i++)
    if (i != best) {
      for (int k = 0; k < 4; k++) others[otherCount][k] = boxes[i][k];
      otherCount++;
    }
  externalAt = millis();
  if (best < 0) {
    boxX0 = -1;
    lastX = lastY = -1;
    return;
  }
  boxX0 = boxes[best][0], boxY0 = boxes[best][1], boxX1 = boxes[best][2], boxY1 = boxes[best][3];
  lastX = (boxX0 + boxX1) / 2.0f;
  lastY = (boxY0 + boxY1) / 2.0f;
  portENTER_CRITICAL(&lock);
  // Mirrored: the camera faces you.
  seenX = -(lastX / w * 2 - 1), seenY = lastY / h * 2 - 1, seenAt = millis(), frames++, ever = true;
  portEXIT_CRITICAL(&lock);
}

bool view(uint16_t* out, uint32_t& seq) {
  if (!ready || !viewLock) return false;
  viewAskedAt = millis() | 1;
  if (viewSeq == seq || !viewBuf || xSemaphoreTake(viewLock, pdMS_TO_TICKS(50)) != pdTRUE) return false;
  memcpy(out, viewBuf, 320 * 240 * 2);
  seq = viewSeq;
  xSemaphoreGive(viewLock);
  return true;
}
bool looked() { return viewAskedAt && millis() - viewAskedAt < LOOKING_MS; }

int faces(float (*out)[3], int most) {
  int n = 0;
#ifdef HAS_FACE_MODEL
  const float w = 320, h = 240;
#else
  const float w = 160, h = 120;
#endif
  auto add = [&](int x0, int y0, int x1, int y1) {
    if (n >= most) return;
    out[n][0] = -((x0 + x1) / w - 1);  // mirrored: the camera faces you
    out[n][1] = (y0 + y1) / h - 1;
    out[n][2] = (y1 - y0) / h;
    n++;
  };
  if (boxX0 < 0) return 0;
  add(boxX0, boxY0, boxX1, boxY1);
  for (int i = 0; i < otherCount && i < MOST_FACES; i++) add(others[i][0], others[i][1], others[i][2], others[i][3]);
  return n;
}

int reg(int address, int mask, int value) {
  sensor_t* s = ready ? esp_camera_sensor_get() : nullptr;
  if (!s || !s->set_reg || !s->get_reg) return -1;
  viewAskedAt = millis() | 1;
  return value < 0 ? s->get_reg(s, address, mask) : s->set_reg(s, address, mask, value) == 0 ? value : -1;
}

int light() { return lightLevel; }
void nightSetting(const char* choice) {
  // "Off", "On" or "Auto" (by itself); checked against on the camera's next look (2 s at most).
  nightMode = !strcasecmp(choice, "on") ? 1 : !strcasecmp(choice, "auto") ? 2 : 0;
}
const char* nightSetting() { return nightMode == 1 ? "On" : nightMode == 2 ? "Auto" : "Off"; }
bool night() { return nightOn; }

const char* finder() {
  if (externalFresh()) return "computer";
#ifdef HAS_FACE_MODEL
  return "robot";
#else
  return "skin";
#endif
}
float fps() { return rate; }

void headAt(float yaw) {
  if (fabsf(yaw - headYaw) < 0.3f) return;
  headYaw = yaw;
  headMovedAt = millis();
}

size_t latest(uint8_t* out, size_t room, uint32_t& seq, float* yaw, bool* still) {
  if (!jpegLock || xSemaphoreTake(jpegLock, pdMS_TO_TICKS(100)) != pdTRUE) return 0;
  size_t n = 0;
  if (jpegLen && jpegSeq != seq && jpegLen <= room) {
    memcpy(out, jpegBuf, jpegLen);
    n = jpegLen;
    seq = jpegSeq;
    if (yaw) *yaw = jpegYaw;
    if (still) *still = jpegStill;
  }
  xSemaphoreGive(jpegLock);
  return n;
}

bool face(float& x, float& y, uint32_t& ageMs, uint32_t& frame) {
  portENTER_CRITICAL(&lock);
  bool got = ever;
  x = seenX, y = seenY, ageMs = millis() - seenAt, frame = frames;
  portEXIT_CRITICAL(&lock);
  return got;
}
}  // namespace Camera
