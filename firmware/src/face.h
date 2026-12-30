// Flash Bot's face on its screen: the same shapes and numbers as
// extension/face.js, drawn into a sprite and pushed at once, so it never
// flickers.
#pragma once
#include <M5Unified.h>

#include "mood.h"

// How its face looks, when a behavior changed it (flashbot/face.h, bot_style): colours as the screen's, sizes in pixels.
struct FaceStyle {
  uint16_t left = 0, right = 0, mouth = 0, background = 0, pupilColour = 0, cheekColour = 0;
  float width = 28, height = 60, apart = 84, round = 1, tilt = 0, pupil = 0, brow = 0, browTilt = 0, cheeks = 0;
  float mouthSize = 1, mouthDown = 0, x = 0, y = 0, reach = 1;
  bool hideEyes = false, hideMouth = false, still = false;
};

// Where something else (a behavior) draws on its face: behind it, in place of its eyes and mouth, over it, or in place
// of all of it.
enum class Layer { Behind, Instead, Over, Whole };

class Face {
 public:
  // DRAW is asked at each layer, with the picture so far: true when it drew there (Whole: it filled it).
  void layers(bool (*draw)(Layer, M5Canvas&)) { layers_ = draw; }
  // The look a behavior gave it, or nullptr for its own. Read each time it is drawn.
  void style(const FaceStyle* s) { style_ = s; }
  // Pixel art for its eyes (left and right), or nullptr: drawn SCALE times as big, NOTHING see-through.
  void eyeArt(M5Canvas* left, M5Canvas* right, float scale, uint16_t nothing) {
    eyeArt_[0] = left, eyeArt_[1] = right, eyeScale_ = scale, eyeNothing_ = nothing;
  }
  // The question on its screen is answered with Yes and No, not Allow and Don't.
  void yesNo(bool on) { yesNo_ = on; }
  void begin();
  void draw(const Pose& pose);
  // A line of text over the whole face: setting up, pairing, errors.
  void message(const String& title, const String& text);
  // The colour of its two pill eyes: "3fa9ff" and the like.
  void setEyes(const String& hex);
  // Someone is watching through its camera (the live view in Flash): a small red light says so.
  void setWatched(bool on) { watched_ = on; }
  // The robots are working out where people are: a small pin says so.
  void setLocating(bool on) { locating_ = on; }
  // Art in place of its face, until hideArt(): a grid of colours (pixel art, W x H, drawn as big
  // as fits), or a JPEG picture; CAPTION under it, or "".
  void showArt(int w, int h, const uint16_t* colours, const String& caption);
  bool showPicture(const uint8_t* jpeg, size_t n, const String& caption);
  void hideArt() { art_on_ = false; }
  bool showingArt() const { return art_on_; }
  // The soonest timer's time left, shown top centre ("" for none).
  void setCountdown(const String& text) { countdown_ = text; }
  // A line of Flash's voice mode, bottom left ("Voice mode paused"), or none.
  void setVoiceNote(const String& text) { voiceNote_ = text; }
  // Its screen, lent to its menu: drawn into, then shown with present().
  M5Canvas& canvas() { return sprite_; }
  void present();
  uint16_t eyeColour() const { return iris_; }

 private:
  void eye(int x, int y, const Pose& p, float gx, float gy, int side);
  void pill(float x, float y, float size, float squash, uint16_t c);
  void mouth(int x, int y, const Pose& p);
  void mouthAt(int x, int y, const Pose& p, uint16_t c, float k);
  void listening(int x, int y, const Pose& p);
  void zzz(float t);
  void dots(float t, int cy);
  void ring(float t, int cy);
  void spinner(float t, int x = 300);
  void mic(float t);
  void pin();
  void card(const Card& c, const Pose& p);
 public:
  // Where a tap on a question's card lands: 'y' (Allow), 'n' (Don't), or 0.
  char answerAt(int x, int y) const;
 private:
  int16_t allowBox_[4] = {0}, denyBox_[4] = {0};
  void glyph(const String& kind, int x, int y, uint16_t c, float t, uint16_t under);
  void lid(int x, int y, int side, bool sad);
  void heart(float x, float y, float size, uint16_t c);
  void caption(const String& text);
  void timerPill();
  void voicePill();
  bool (*layers_)(Layer, M5Canvas&) = nullptr;
  bool drew(Layer where) { return layers_ && layers_(where, sprite_); }
  const FaceStyle* style_ = nullptr;
  M5Canvas* eyeArt_[2] = {nullptr, nullptr};
  float eyeScale_ = 1;
  uint16_t eyeNothing_ = 0;
  bool yesNo_ = false;
  uint16_t behind() const;
  void box(float x, float y, float halfW, float halfH, float corner, float lean, uint16_t c);
  void brow(float x, float y, int side, bool sad, bool angry);
  M5Canvas art_{&M5.Display};
  bool art_on_ = false;
  M5Canvas sprite_{&M5.Display};
  uint16_t iris_ = 0xF7BD;  // #f5f4ef
  bool watched_ = false, locating_ = false;
  String countdown_;
  String voiceNote_;
};
