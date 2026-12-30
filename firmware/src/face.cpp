#include "face.h"

#include <math.h>

#include "config.h"
#include "screen.h"

namespace {
// Its background: dark grey, or black with Black background on.
inline uint16_t bg() { return Screen::bg(); }
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t EYE = rgb(0xf5, 0xf4, 0xef);
const uint16_t CARD = rgb(0x30, 0x30, 0x2e), CARD_SUB = rgb(0xc3, 0xc0, 0xb6), ACCENT = rgb(0xd9, 0x77, 0x57);
const uint16_t DONE = rgb(0x62, 0xc0, 0x73), ASK = rgb(0xf2, 0xb6, 0x4c);

// Quick, then settling: K (0..1) eased out.
float easeOut(float k) {
  k = constrain(k, 0.0f, 1.0f);
  return 1 - (1 - k) * (1 - k) * (1 - k);
}

// A over B, K of the way (0..1).
uint16_t mix(uint16_t a, uint16_t b, float k) {
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t(br + (ar - br) * k + .5f) << 11) | (uint16_t(bg + (ag - bg) * k + .5f) << 5) | uint16_t(bb + (ab - bb) * k + .5f);
}

// A thick arc from A to B (radians, clockwise from 3 o'clock, as canvas draws them).
void arc(M5Canvas& s, int x, int y, int r, float a, float b, int width, uint16_t c) {
  // M5GFX measures arcs in degrees, clockwise from 3 o'clock: the same way.
  s.fillArc(x, y, r + width / 2, r - width / 2, a * 180 / PI, b * 180 / PI, c);
}
}  // namespace

void Face::begin() {
  sprite_.setPsram(true);
  sprite_.setColorDepth(16);
  sprite_.createSprite(FACE_W, FACE_H);
  art_.setPsram(true);
  art_.setColorDepth(16);
  art_.createSprite(FACE_W, FACE_H);
}

void Face::caption(const String& text) {
  if (!text.length()) return;
  art_.setFont(&fonts::FreeSansBold9pt7b);
  art_.setTextDatum(textdatum_t::middle_center);
  String line = text.substring(0, 40);
  int w = min(FACE_W - 16, (int)art_.textWidth(line) + 24);
  art_.fillSmoothRoundRect(FACE_W / 2 - w / 2, FACE_H - 34, w, 26, 13, CARD);
  art_.setTextColor(EYE);
  art_.drawString(line, FACE_W / 2, FACE_H - 21);
  art_.setFont(nullptr);
}

void Face::showArt(int w, int h, const uint16_t* colours, const String& text) {
  if (w <= 0 || h <= 0) return;
  art_.fillScreen(bg());
  // As big as fits, whole screen pixels to each art pixel so its edges stay crisp; room for a caption.
  int room = text.length() ? FACE_H - 40 : FACE_H;
  int k = max(1, min(FACE_W / w, room / h));
  int x0 = (FACE_W - w * k) / 2, y0 = (room - h * k) / 2;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) art_.fillRect(x0 + x * k, y0 + y * k, k, k, colours[y * w + x]);
  caption(text);
  art_on_ = true;
}

bool Face::showPicture(const uint8_t* jpeg, size_t n, const String& text) {
  art_.fillScreen(bg());
  // Fitted to the screen, centred: Flash sends it at most 320 x 240 already.
  bool ok = art_.drawJpg(jpeg, n, 0, 0, FACE_W, FACE_H, 0, 0, 0.0f, 0.0f, datum_t::middle_center);
  caption(text);
  art_on_ = ok;
  return ok;
}

void Face::present() { Screen::present(sprite_); }

// A map pin, top left (beside the camera's red light when that is on): the robots are working out where people are,
// and anyone in the room can see that they are.
void Face::pin() {
  const int x = watched_ ? 38 : 18, y = 16;
  sprite_.fillSmoothCircle(x, y, 6, iris_);
  sprite_.fillTriangle(x - 5, y + 3, x + 5, y + 3, x, y + 12, iris_);
  sprite_.fillSmoothCircle(x, y, 2, bg());
}

void Face::draw(const Pose& p) {
  if (art_on_) {
    // Showing art: that, with the camera light and the timer over it as ever.
    art_.pushSprite(&sprite_, 0, 0);
    if (watched_) sprite_.fillSmoothCircle(18, 18, 5, rgb(0xe5, 0x48, 0x4d));
    if (locating_) pin();
    if (countdown_.length()) timerPill();
    Screen::present(sprite_);
    return;
  }
  if (drew(Layer::Whole)) {
    // A behavior's whole screen: its own, with only what must be seen over it (a card, the camera's light, a timer).
    if (p.card) card(*p.card, p);
    if (watched_) sprite_.fillSmoothCircle(18, 18, 5, rgb(0xe5, 0x48, 0x4d));
    if (locating_) pin();
    if (countdown_.length() && !p.card) timerPill();
    Screen::present(sprite_);
    return;
  }
  sprite_.fillScreen(behind());
  drew(Layer::Behind);
  float lift = p.card ? -30 * easeOut(p.cardAge / .32f) : 0;
  float breathe = p.state == State::Sleep ? sinf(p.t * 1.1f) * 2.5f : sinf(p.t * 1.6f) * 1;
  if (style_ && style_->still) breathe = 0;
  int cy = 104 + lift + breathe;
  // The eyes glide to where they look, never jump: the camera's guess wobbles a little each picture.
  static float lookX = 0, lookY = 0;
  lookX += (p.gazeX - lookX) * 0.18f;
  lookY += (p.gazeY - lookY) * 0.18f;
  float gx = lookX * 10, gy = lookY * 9;
  if (!drew(Layer::Instead)) {
    int cx = 160, ey = cy + 8, my = cy + 50;
    float half = 42;
    if (style_) {
      cx += style_->x, ey += style_->y, my += style_->y + style_->mouthDown + (style_->height - 60) * 0.35f;
      half = style_->apart / 2;
      gx *= style_->reach, gy *= style_->reach;
      if (style_->cheeks > 0)
        for (int side = -1; side <= 1; side += 2)
          sprite_.fillEllipse(cx + side * (half + 24), my - 6, 7 + 11 * style_->cheeks, 4 + 6 * style_->cheeks, style_->cheekColour);
    }
    if (!style_ || !style_->hideEyes) {
      eye(cx - half, ey, p, gx, gy, -1);
      eye(cx + half, ey, p, gx, gy, 1);
    }
    if (!style_ || !style_->hideMouth) {
      if (p.state == State::Listening && p.mouth == Mouth::Listen) listening(cx, my, p);
      else mouth(cx, my, p);
    }
  }
  if (p.state == State::Sleep) zzz(p.t);
  if (p.state == State::Thinking) dots(p.t, cy);
  if (p.state == State::Listening) ring(p.t, cy);
  if (p.card) card(*p.card, p);
  if (p.busy && p.state != State::Thinking && !p.card) spinner(p.t, p.voice ? 20 : 300);
  if (p.voice) mic(p.t);
  // Its camera is being watched: a red light top left, as a webcam has, for as long as it is.
  if (watched_) sprite_.fillSmoothCircle(18, 18, 5, rgb(0xe5, 0x48, 0x4d));
  if (locating_) pin();
  if (countdown_.length() && !p.card) timerPill();
  if (voiceNote_.length() && !p.card) voicePill();
  drew(Layer::Over);
  Screen::present(sprite_);
}

uint16_t Face::behind() const { return style_ ? style_->background : bg(); }

// Two upright pills in its eye colour, solid, no pupils: the whole eye moves as it looks,
// and squashes to blink.
void Face::eye(int x, int y, const Pose& p, float gx, float gy, int side) {
  const uint16_t iris_ = style_ ? (side < 0 ? style_->left : style_->right) : this->iris_;
  if (style_ && style_->brow > 0)
    brow(x + gx, y + gy - style_->height / 2 - style_->brow * .6f, side, p.eyes == Eyes::Sad, p.eyes == Eyes::Angry);
  if (eyeArt_[side > 0] && p.eyes != Eyes::Closed) {
    float squash = p.eyes == Eyes::Blink ? .12f : p.eyes == Eyes::Sleepy ? .5f : 1, size = p.eyes == Eyes::Wide ? 1.1f : 1;
    if (p.eyes == Eyes::Wink && side > 0) squash = .12f;
    eyeArt_[side > 0]->pushRotateZoom(&sprite_, x + gx * 1.6f, y + gy * 1.3f, 0, eyeScale_ * size, eyeScale_ * size * squash, eyeNothing_);
    return;
  }
  if (p.eyes == Eyes::Closed) {
    arc(sprite_, x, y - 2, 11, 0.22f * PI, 0.78f * PI, 5, iris_);
    return;
  }
  if (p.eyes == Eyes::Happy || (p.eyes == Eyes::Wink && side > 0)) {
    arc(sprite_, x, y + 10, 12, 1.22f * PI, 1.78f * PI, 5, iris_);
    return;
  }
  if (p.eyes == Eyes::Heart) {
    heart(x + gx, y + gy, 1 + sinf(p.t * 7) * 0.06f, rgb(0xff, 0x5a, 0x7a));
    return;
  }
  if (p.eyes == Eyes::Sad || p.eyes == Eyes::Angry) {
    pill(x + gx, y + gy + 4, 1, 0.9f, iris_);
    lid(x + gx, y + gy + 4, side, p.eyes == Eyes::Sad);
    return;
  }
  if (p.eyes == Eyes::Dizzy) {
    // A spiral, turning: arcs growing round from the middle.
    float spin = p.t * 6 * side;
    for (int i = 0; i < 4; i++) {
      float a = spin + i * 1.6f;
      arc(sprite_, x, y, 4 + i * 4, a, a + 2.4f, 3, iris_);
    }
    return;
  }
  if (p.eyes == Eyes::Squint) {
    pill(x + gx, y + gy, side < 0 ? 0.9f : 1.08f, side < 0 ? 0.4f : 1, iris_);
    return;
  }
  bool wide = p.eyes == Eyes::Wide, sleepy = p.eyes == Eyes::Sleepy, blink = p.eyes == Eyes::Blink;
  float squash = blink ? .12f : sleepy ? .45f : 1;
  if (style_) {
    float ex = x + gx * 1.6f, ey = y + gy * 1.3f + (sleepy ? 10 : 0), size = wide ? 1.08f : 1;
    float hw = style_->width / 2 * size, hh = style_->height / 2 * size, corner = min(hw, hh) * constrain(style_->round, 0.0f, 1.0f);
    float lean = style_->tilt * PI / 180 * -side;
    box(ex, ey, hw, max(2.0f, hh * squash), min(corner, hh * squash), lean, iris_);
    if (style_->pupil > 0 && !blink) {
      float r = min(hw, hh * squash) * constrain(style_->pupil, 0.0f, 1.0f);
      sprite_.fillSmoothCircle(ex + gx / 10 * max(0.0f, hw - r) * .8f, ey + gy / 9 * max(0.0f, hh * squash - r) * .6f, r, style_->pupilColour);
    }
    return;
  }
  pill(x + gx * 1.6f, y + gy * 1.3f + (sleepy ? 10 : 0), wide ? 1.08f : 1, squash, iris_);
}

// The eye's shape, the same numbers as extension/face.js: a pill, LEAN radians off upright (0: straight
// up), its round ends R_TOP and R_BOTTOM wide, LENGTH apart.
namespace {
constexpr float LEAN = 0, R_TOP = 14, R_BOTTOM = 14, LENGTH = 32;
}

// The pill, centred on X, Y, SIZE times as big, squashed to SQUASH of its height; soft edged.
void Face::pill(float x, float y, float size, float squash, uint16_t c) {
  const float r1 = R_BOTTOM * size, r2 = R_TOP * size, h = LENGTH * size;
  const float ux = sinf(LEAN), uy = -cosf(LEAN);  // up the pill, on screen (y down)
  const float b = (r1 - r2) / h, a = sqrtf(1 - b * b);
  const float half = (h / 2 + r1) * squash + 2, wide = h / 2 * ux + r1 + 2;
  for (int py = floorf(y - half); py <= ceilf(y + half); py++) {
    // Undo the squash: this row, as it would be on the unsquashed pill.
    float qy = (py + .5f - y) / squash;
    for (int px = floorf(x - wide); px <= ceilf(x + wide); px++) {
      float qx = px + .5f - x;
      // From the bottom end's centre, along the pill and across it.
      float dx = qx + ux * h / 2, dy = qy + uy * h / 2;
      float along = dx * ux + dy * uy, across = fabsf(dx * -uy + dy * ux);
      float k2 = -b * across + a * along, d;
      if (k2 < 0) d = sqrtf(across * across + along * along) - r1;
      else if (k2 > a * h) d = sqrtf(across * across + (along - h) * (along - h)) - r2;
      else d = a * across + b * along - r1;
      float out = d * fminf(1, squash * 1.6f);  // pixels outside the edge, roughly
      if (out >= .5f) continue;
      float k = out <= -.5f ? 1 : .5f - out;
      sprite_.drawPixel(px, py, k >= 1 ? c : mix(c, sprite_.readPixel(px, py), k));
    }
  }
}

// A box with round corners, HALFW and HALFH either side of X, Y, leaning LEAN radians; soft edged.
void Face::box(float x, float y, float halfW, float halfH, float corner, float lean, uint16_t c) {
  const float cs = cosf(lean), sn = sinf(lean);
  const float rx = fabsf(halfW * cs) + fabsf(halfH * sn) + 1, ry = fabsf(halfW * sn) + fabsf(halfH * cs) + 1;
  for (int py = floorf(y - ry); py <= ceilf(y + ry); py++) {
    if (py < 0 || py >= FACE_H) continue;
    for (int px = max(0, (int)floorf(x - rx)); px <= min(FACE_W - 1, (int)ceilf(x + rx)); px++) {
      float dx = px + .5f - x, dy = py + .5f - y;
      float u = fabsf(dx * cs + dy * sn) - (halfW - corner), v = fabsf(dy * cs - dx * sn) - (halfH - corner);
      float ou = fmaxf(u, 0), ov = fmaxf(v, 0);
      float d = sqrtf(ou * ou + ov * ov) + fminf(fmaxf(u, v), 0) - corner;
      if (d >= .5f) continue;
      sprite_.drawPixel(px, py, d <= -.5f ? c : mix(c, sprite_.readPixel(px, py), .5f - d));
    }
  }
}

void Face::brow(float x, float y, int side, bool sad, bool angry) {
  float lean = (style_->browTilt + (angry ? 18 : sad ? -18 : 0)) * PI / 180 * side;
  float hw = style_->width * .62f, dx = hw * cosf(lean), dy = hw * sinf(lean);
  // Plus leans the inner end down: on the left eye that is its right end.
  sprite_.drawWideLine(x - dx, y + dy, x + dx, y - dy, 3, side < 0 ? style_->left : style_->right);
}

// Listening: a dot where its mouth is, in its eye colour, swelling as you speak.
void Face::listening(int x, int y, const Pose& p) {
  float r = 6 + p.level * 5 + sinf(p.t * 4) * .6f;
  sprite_.fillSmoothCircle(x, y, r, iris_);
}

void Face::mouth(int x, int y, const Pose& p) {
  if (style_) mouthAt(x, y, p, style_->mouth, style_->mouthSize);
  else mouthAt(x, y, p, EYE, 1);
}

void Face::mouthAt(int x, int y, const Pose& p, uint16_t c, float k) {
  switch (p.mouth) {
    case Mouth::Talk:
      sprite_.fillEllipse(x, y, 11 * k, (3 + p.level * 15) * k, c);
      return;
    case Mouth::O:
      sprite_.fillEllipse(x, y, 7 * k, 8 * k, c);
      return;
    case Mouth::Listen:
      sprite_.fillCircle(x, y, 5 * k, c);
      return;
    case Mouth::Yawn:
      sprite_.fillEllipse(x, y + 2, 10 * k, 13 * k, c);
      return;
    case Mouth::Grin:
      arc(sprite_, x, y - 9 * k, 13 * k, 0.2f * PI, 0.8f * PI, 5, c);
      return;
    case Mouth::Hmm:
      sprite_.drawWideLine(x - 7 * k, y, x + 7 * k, y, 2.5f, c);
      return;
    case Mouth::Sleep:
      arc(sprite_, x, y - 2 * k, 6 * k, 0.2f * PI, 0.8f * PI, 4, c);
      return;
    case Mouth::Frown:
      arc(sprite_, x, y + 9 * k, 10 * k, 1.25f * PI, 1.75f * PI, 5, c);
      return;
    default:
      // A small smile.
      arc(sprite_, x, y - 7 * k, 9 * k, 0.25f * PI, 0.75f * PI, 5, c);
  }
}

// A lid across the top of an eye, sloping: down to the outside (sad) or to the inside (angry).
void Face::lid(int x, int y, int side, bool sad) {
  int in = x - side * 22, out = x + side * 22;
  int high = y - 40, inY = sad ? y - 24 : y + 2, outY = sad ? y + 2 : y - 24;
  sprite_.fillTriangle(in, high, out, high, out, outY, behind());
  sprite_.fillTriangle(in, high, out, outY, in, inY, behind());
}

// A heart for an eye, SIZE times the usual.
void Face::heart(float x, float y, float size, uint16_t c) {
  float r = 11 * size;
  sprite_.fillSmoothCircle(x - r * 0.9f, y - r * 0.5f, r, c);
  sprite_.fillSmoothCircle(x + r * 0.9f, y - r * 0.5f, r, c);
  sprite_.fillTriangle(x - r * 1.85f, y - r * 0.15f, x + r * 1.85f, y - r * 0.15f, x, y + r * 2, c);
}

void Face::zzz(float t) {
  sprite_.setTextColor(CARD_SUB);
  sprite_.setTextDatum(textdatum_t::baseline_left);
  for (int i = 0; i < 3; i++) {
    float p = fmodf(t * 0.35f + i / 3.0f, 1);
    if (sinf(p * PI) < 0.25f) continue;
    sprite_.setTextSize(1 + p * 1.5f);
    sprite_.drawString("z", 238 + p * 40, 70 - p * 50, &fonts::FreeSansBold9pt7b);
  }
  sprite_.setTextSize(1);
}

void Face::dots(float t, int cy) {
  sprite_.fillEllipse(266, cy - 66, 34, 18, CARD);
  sprite_.fillCircle(236, cy - 40, 5, CARD);
  for (int i = 0; i < 3; i++) {
    float up = fmaxf(0, sinf(t * 6 - i * 0.8f)) * 4;
    sprite_.fillCircle(252 + i * 14, cy - 66 - up, 4, EYE);
  }
}

void Face::ring(float t, int cy) {
  for (int side = -1; side <= 1; side += 2) {
    for (int i = 0; i < 2; i++) {
      float p = fmodf(t * 1.4f + i * 0.5f, 1);
      if (p > 0.8f) continue;
      float a = side < 0 ? 0.65f * PI : -0.35f * PI, b = side < 0 ? 1.35f * PI : 0.35f * PI;
      arc(sprite_, 160 + side * 128, cy + 10, 8 + p * 14, a, b, 3, ACCENT);
    }
  }
}

// Voice mode is on: a small mic in the top right, glowing softly. Say "voice off" to end it.
void Face::mic(float t) {
  const int x = 300, y = 20;
  uint16_t c = sinf(t * 3) > -0.2f ? ACCENT : CARD_SUB;
  sprite_.fillSmoothRoundRect(x - 3, y - 9, 7, 12, 3, c);
  arc(sprite_, x, y - 1, 6, 0.1f * PI, 0.9f * PI, 2, c);
  sprite_.drawWideLine(x, y + 5, x, y + 9, 1, c);
}

void Face::spinner(float t, int x) {
  float a = fmodf(t * 5, 2 * PI);
  arc(sprite_, x, 20, 8, a, a + 1.4f * PI, 3, ACCENT);
}

static String fit(M5Canvas& s, const String& text, int width, int& from) {
  // As many whole words from FROM as fit in WIDTH.
  String line;
  int at = from;
  while (at < (int)text.length()) {
    int next = text.indexOf(' ', at);
    if (next < 0) next = text.length();
    String word = text.substring(at, next);
    String tried = line.length() ? line + " " + word : word;
    if (s.textWidth(tried) > width && line.length()) break;
    line = tried;
    at = next + 1;
  }
  from = at;
  return line;
}

namespace {
// Each kind of card's colour, as extension/face.js has them.
uint16_t kindColour(const String& kind) {
  if (kind == "done") return DONE;
  if (kind == "ask" || kind == "alarm") return ASK;
  if (kind == "ping") return rgb(0x8f, 0xb4, 0xff);
  if (kind == "hello") return rgb(0xf2, 0x8f, 0xb0);
  if (kind == "warn") return rgb(0xe5, 0x48, 0x4d);
  return ACCENT;
}
const uint16_t EDGE = rgb(0x3d, 0x3d, 0x3a);
}  // namespace

// The badge's picture for KIND, in COLOUR, centred on X, Y (as face.js draws it).
void Face::glyph(const String& kind, int x, int y, uint16_t c, float t, uint16_t under) {
  M5Canvas& s = sprite_;
  if (kind == "done") {
    s.drawWideLine(x - 6, y, x - 2, y + 5, 2.5f, c);
    s.drawWideLine(x - 2, y + 5, x + 7, y - 5, 2.5f, c);
  } else if (kind == "ask") {
    arc(s, x, y - 3, 5, 1.1f * PI, 2.4f * PI, 3, c);
    s.drawWideLine(x + 2, y + 1, x, y + 3, 2.5f, c);
    s.fillSmoothCircle(x, y + 8, 2, c);
  } else if (kind == "warn") {
    s.drawWideLine(x, y - 7, x, y + 2, 2.5f, c);
    s.fillSmoothCircle(x, y + 7, 2, c);
  } else if (kind == "status") {
    float a = fmodf(t * 5, 2 * PI);
    arc(s, x, y, 7, a, a + 1.4f * PI, 3, c);
  } else if (kind == "ping") {
    arc(s, x, y, 3, 0, 2 * PI, 2, c);
    arc(s, x, y, 7, .25f * PI, 1.95f * PI, 3, c);
    s.drawWideLine(x + 3, y - 1, x + 3, y + 2.5f, 2, c);
    s.drawWideLine(x + 3, y + 2.5f, x + 7, y + 2.5f, 2, c);
  } else if (kind == "hello") {
    const float r = 3.6f;
    s.fillSmoothCircle(x - r * .9f, y - r * .4f, r, c);
    s.fillSmoothCircle(x + r * .9f, y - r * .4f, r, c);
    s.fillTriangle(x - r * 1.85f, y - r * .1f, x + r * 1.85f, y - r * .1f, x, y + r * 1.9f, c);
  } else if (kind == "alarm") {
    arc(s, x, y + 1, 7, 0, 2 * PI, 2, c);
    s.drawWideLine(x, y - 2, x, y + 1, 2, c);
    s.drawWideLine(x, y + 1, x + 3, y + 3, 2, c);
  } else {  // a bell
    s.fillSmoothCircle(x, y - 2, 5, c);
    s.fillRect(x - 5, y - 2, 11, 5, c);
    s.fillTriangle(x - 5, y + 1, x - 8, y + 4, x - 5, y + 4, c);
    s.fillTriangle(x + 5, y + 1, x + 8, y + 4, x + 5, y + 4, c);
    s.fillRect(x - 5, y + 3, 11, 2, c);
    s.fillSmoothCircle(x, y + 6, 2, c);
  }
  (void)under;
}

// A card for what Flash says, as extension/face.js draws it: it slides up from the bottom, a coloured badge for
// its kind, its title and up to two lines, a thin line along its foot running down as its time goes, and "+2"
// when more wait behind it.
void Face::card(const Card& c, const Pose& p) {
  uint16_t colour = kindColour(c.kind);
  const int x = 10, w = 300, textW = w - 58 - 14;
  sprite_.setFont(&fonts::FreeSans9pt7b);
  String lines[2];
  int n = 0, at = 0;
  while (n < 2 && at < (int)c.text.length()) {
    lines[n] = fit(sprite_, c.text, textW, at);
    if (n == 1 && at < (int)c.text.length()) {
      while (lines[1].length() && sprite_.textWidth(lines[1] + "...") > textW) lines[1].remove(lines[1].length() - 1);
      lines[1] += "...";
    }
    n++;
  }
  // A question it can answer has its two buttons under the words.
  const bool answerable = c.askId.length() > 0;
  const int BTN = 40;
  const int h = (n > 1 ? 78 : n ? 64 : 52) + (answerable ? BTN + 8 : 0), rest = FACE_H - 8 - h;
  const int y = rest + (1 - easeOut(p.cardAge / .32f)) * (h + 16);
  sprite_.fillSmoothRoundRect(x, y, w, h, 18, EDGE);
  sprite_.fillSmoothRoundRect(x + 1, y + 1, w - 2, h - 2, 17, CARD);
  // the badge
  // The words and the badge centred in the card: above the time line, where it has one, or in the middle of it
  // ("Working on it" stays up until the work is done, so has none).
  const bool timed = c.kind != "status";
  const int room = h - (timed ? 8 : 0) - (answerable ? BTN + 8 : 0), CAP = 13;
  const int block = CAP + 3 + (n ? 19 + (n - 1) * 16 : 0);
  const int top = y + (room - block) / 2 + CAP;
  const int bx = x + 30, by = y + room / 2;
  sprite_.fillSmoothCircle(bx, by, 17, mix(colour, CARD, .22f));
  glyph(c.kind, bx, by, colour, p.t, CARD);
  // the words
  const int tx = x + 58;
  sprite_.setTextDatum(textdatum_t::baseline_left);
  sprite_.setFont(&fonts::FreeSansBold9pt7b);
  sprite_.setTextColor(EYE);
  at = 0;
  sprite_.drawString(fit(sprite_, c.title.length() ? c.title : String("Flash"), textW - (p.waiting ? 30 : 0), at), tx, top);
  sprite_.setFont(&fonts::FreeSans9pt7b);
  sprite_.setTextColor(CARD_SUB);
  for (int i = 0; i < n; i++) sprite_.drawString(lines[i], tx, top + 19 + i * 16);
  // more waiting
  if (p.waiting) {
    String label = "+" + String(p.waiting);
    int pw = sprite_.textWidth(label) + 14;
    sprite_.fillSmoothRoundRect(x + w - 12 - pw, y + 10, pw, 20, 10, EDGE);
    sprite_.setTextDatum(textdatum_t::middle_center);
    sprite_.drawString(label, x + w - 12 - pw / 2, y + 20);
  }
  if (answerable) {
    const int by2 = y + room + 2, bw = (w - 30) / 2;
    const int16_t deny[4] = {int16_t(x + 10), int16_t(by2), int16_t(bw), int16_t(BTN)};
    const int16_t allow[4] = {int16_t(x + 20 + bw), int16_t(by2), int16_t(bw), int16_t(BTN)};
    memcpy(denyBox_, deny, sizeof deny);
    memcpy(allowBox_, allow, sizeof allow);
    sprite_.fillSmoothRoundRect(deny[0], deny[1], deny[2], deny[3], 12, EDGE);
    sprite_.fillSmoothRoundRect(allow[0], allow[1], allow[2], allow[3], 12, (uint16_t)0x3D4B);
    sprite_.setFont(&fonts::FreeSansBold9pt7b);
    sprite_.setTextDatum(textdatum_t::middle_center);
    sprite_.setTextColor(EYE);
    sprite_.drawString(yesNo_ ? "No" : "Don't", deny[0] + deny[2] / 2, deny[1] + BTN / 2 + 1);
    sprite_.setTextColor((uint16_t)0xFFFF);
    sprite_.drawString(yesNo_ ? "Yes" : "Allow", allow[0] + allow[2] / 2, allow[1] + BTN / 2 + 1);
  } else {
    denyBox_[2] = allowBox_[2] = 0;
  }
  // its time running down
  if (timed) {
    int len = (w - 44) * p.cardLeft;
    if (len > 2) sprite_.drawWideLine(x + 22, y + h - 4, x + 22 + len, y + h - 4, 1.5f, mix(colour, CARD, .55f));
  }
  sprite_.setFont(nullptr);
}

char Face::answerAt(int px, int py) const {
  auto in = [&](const int16_t* b) { return b[2] > 0 && px >= b[0] - 4 && px < b[0] + b[2] + 4 && py >= b[1] - 6 && py < b[1] + b[3] + 6; };
  return in(allowBox_) ? 'y' : in(denyBox_) ? 'n' : 0;
}

// The soonest timer, top centre: a little clock and the time left, on a pill.
void Face::timerPill() {
  sprite_.setFont(&fonts::FreeSansBold9pt7b);
  sprite_.setTextDatum(textdatum_t::middle_left);
  int tw = sprite_.textWidth(countdown_), w = tw + 46, x = 160 - w / 2;
  sprite_.fillSmoothRoundRect(x, 8, w, 28, 14, CARD);
  arc(sprite_, x + 18, 22, 6, 0, 2 * PI, 2, ASK);
  sprite_.drawWideLine(x + 18, 19, x + 18, 22, 1.5f, ASK);
  sprite_.drawWideLine(x + 18, 22, x + 20.5f, 23.5f, 1.5f, ASK);
  sprite_.setTextColor(EYE);
  sprite_.drawString(countdown_, x + 32, 23);
  sprite_.setFont(nullptr);
}

// Voice mode's line, in a pill at the bottom left with the face's own edge: a pause mark, then the words.
void Face::voicePill() {
  sprite_.setFont(&fonts::FreeSans9pt7b);
  sprite_.setTextDatum(textdatum_t::middle_left);
  int tw = sprite_.textWidth(voiceNote_), w = tw + 40, h = 26, x = 14, y = FACE_H - 14 - h;
  sprite_.fillSmoothRoundRect(x, y, w, h, h / 2, CARD);
  sprite_.fillSmoothRoundRect(x + 12, y + 8, 3, 10, 1, ASK);
  sprite_.fillSmoothRoundRect(x + 18, y + 8, 3, 10, 1, ASK);
  sprite_.setTextColor(CARD_SUB);
  sprite_.drawString(voiceNote_, x + 30, y + h / 2 + 1);
  sprite_.setFont(nullptr);
}

void Face::setEyes(const String& hex) {
  String v = hex;
  v.trim();
  if (v.startsWith("#")) v.remove(0, 1);
  if (v.length() != 6) return;
  for (char c : v)
    if (!isxdigit(c)) return;
  long n = strtol(v.c_str(), nullptr, 16);
  iris_ = rgb(n >> 16, (n >> 8) & 0xFF, n & 0xFF);
}

void Face::message(const String& title, const String& text) {
  // Its two eyes, small and calm, over the title: it is still itself while it sets up or restarts.
  sprite_.fillScreen(bg());
  int lines = 0, at = 0;
  sprite_.setFont(&fonts::FreeSans9pt7b);
  while (at < (int)text.length() && lines < 4) fit(sprite_, text, FACE_W - 48, at), lines++;
  int top = 120 - (52 + 34 + lines * 21) / 2;
  sprite_.fillSmoothRoundRect(FACE_W / 2 - 22, top, 12, 30, 6, iris_);
  sprite_.fillSmoothRoundRect(FACE_W / 2 + 10, top, 12, 30, 6, iris_);
  sprite_.setTextDatum(textdatum_t::middle_center);
  sprite_.setFont(&fonts::FreeSansBold12pt7b);
  sprite_.setTextColor(EYE);
  sprite_.drawString(title, FACE_W / 2, top + 58);
  sprite_.setFont(&fonts::FreeSans9pt7b);
  sprite_.setTextColor(CARD_SUB);
  at = 0;
  int y = top + 90;
  for (int i = 0; i < lines; i++, y += 21) sprite_.drawString(fit(sprite_, text, FACE_W - 48, at), FACE_W / 2, y);
  sprite_.setFont(nullptr);
  Screen::present(sprite_);
}
