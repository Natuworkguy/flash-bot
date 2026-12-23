// Flash Bot's face on its screen: the same shapes and numbers as
// extension/face.js, drawn into a sprite and pushed at once, so it never
// flickers.
#pragma once
#include <M5Unified.h>

#include "mood.h"

class Face {
 public:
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
  void eye(int x, int y, const Pose& p, float gx, float gy);
  void pill(float x, float y, float size, float squash, uint16_t c);
  void mouth(int x, int y, const Pose& p);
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
  M5Canvas art_{&M5.Display};
  bool art_on_ = false;
  M5Canvas sprite_{&M5.Display};
  uint16_t iris_ = 0xF7BD;  // #f5f4ef
  bool watched_ = false, locating_ = false;
  String countdown_;
  String voiceNote_;
};
