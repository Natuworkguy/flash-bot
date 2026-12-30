// The robot's own parts and doings, as main.cpp has them, for behaviors' functions: only ever used on the main loop.
#pragma once
#include "../face.h"
#include "../head.h"
#include "../mood.h"

namespace Robot {
Face& face();
Head& head();
Mood& mood();
float now();  // seconds, as its mood counts them
void timer(float seconds, const String& label);
void timersOff();
void brightness(int percent);  // -1: its own again
// A question on its screen, answered Yes or No; and how it went: 1, 0, or -1 not yet.
void ask(const String& question);
int answered();
bool stillAsking();
void playSteps(const bot_step* steps, int n);
String remoteName(const String& code);  // the learned button with that code, or ""
}  // namespace Robot
