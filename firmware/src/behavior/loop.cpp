#include "loop.h"

namespace Behaviors {
void beginParts() {
  if (!bot_behavior_count) return;
  beginShow();
  beginMove();
  beginSounds();
  beginSenses();
  beginKeep();
  beginTalk();
  beginDirect();
}

void partsTick(float) {
  lightsTick();
  soundsTick();
  sensesTick();
  keepTick();
}

void pose(Pose& p, float t, float, bool& exact) {
  posed(p, t);
  moveHead(p, t, exact);
}
}  // namespace Behaviors
