// Flash Bot's moods, step by step: node --test tests
"use strict";
const test = require("node:test");
const assert = require("node:assert");
const { Mood, T } = require("../extension/mood.js");

test("it dozes off when nothing happens, and wakes to the wake word", () => {
  const m = new Mood(0);
  assert.equal(m.tick(10).state, "idle");
  assert.equal(m.tick(T.sleepAfter + 1).state, "sleep");
  m.wake(400);
  assert.equal(m.tick(400.2).state, "listening");       // listening at once: no stretch first
});

test("listening, it looks at your face", () => {
  const m = new Mood(0);
  m.wake(1);
  m.sees({ x: 0.5, y: -0.4 });
  const pose = m.tick(1.5);
  assert.equal(pose.state, "listening");
  assert.ok(pose.head.yaw > 10 && pose.head.pitch > 5);   // turned toward you, and up
  assert.equal(pose.gaze.x, 0.5);
});

test("nobody speaks: back to idle", () => {
  const m = new Mood(0);
  m.wake(1);
  assert.equal(m.tick(1 + T.listen + 0.1).state, "idle");
});

test("a notification while asleep: it looks up, shows it, and goes back to sleep", () => {
  const m = new Mood(0);
  m.tick(T.sleepAfter + 1);
  m.status({ kind: "notify", title: "Reminder", text: "Stretch" }, 400);
  const up = m.tick(400.1);
  assert.equal(up.state, "alert");
  assert.equal(up.card.title, "Reminder");
  assert.ok(up.head.pitch > 10);                           // looking up at you
  assert.equal(m.tick(400 + T.card + 0.2).state, "sleep");
  assert.equal(m.tick(400 + T.card + 30).state, "sleep");
});

test("Flash starting and finishing work elsewhere comes as status cards", () => {
  const m = new Mood(0);
  m.flashBusy("c1", "Fix the login page", true, false, 1);
  const working = m.tick(1.1);
  assert.equal(working.card.kind, "status");
  assert.equal(working.card.text, "Fix the login page");
  assert.equal(working.busy, 1);
  m.tick(20);
  m.flashBusy("c1", "Fix the login page", false, false, 30);
  const done = m.tick(30.1);
  assert.equal(done.card.kind, "done");
  assert.equal(done.eyes === "happy" || done.eyes === "blink", true);
  // Its own chat: no card, its thinking face is enough.
  m.tick(60);
  m.flashBusy("mine", "Bot", true, true, 61);
  assert.equal(m.tick(61.1).card, null);
});

test("cards wait while it is talking to you", () => {
  const m = new Mood(0);
  m.speaking(0.5, 1);
  m.status({ kind: "notify", title: "Later" }, 1.2);
  assert.equal(m.tick(1.3).state, "speaking");
  m.spoke(2);
  m.tick(2.1);
  assert.equal(m.tick(2 + T.happy + 0.1).card.title, "Later");
});

test("talking moves the mouth with the sound", () => {
  const m = new Mood(0);
  m.speaking(0.8, 1);
  const p = m.tick(1.05);
  assert.equal(p.mouth, "talk");
  assert.equal(p.level, 0.8);
});

test("it blinks now and then, never asleep", () => {
  const m = new Mood(0);
  let blinks = 0;
  for (let t = 0; t < 30; t += 0.05) if (m.tick(t).eyes === "blink") blinks++;
  assert.ok(blinks > 3);
  const s = new Mood(0);
  s._to("sleep", 0);
  for (let t = 0; t < 30; t += 0.05) assert.notEqual(s.tick(t).eyes, "blink");
});

test("voice mode: it listens again after each reply until you say voice off", () => {
  const m = new Mood(0);
  m.wake(1);
  assert.equal(m.tick(1.1).voice, true);              // the "voice off" pill shows
  m.heard(3);
  m.speaking(0.5, 5);
  m.spoke(7);
  assert.equal(m.tick(7 + T.happy + 0.1).state, "listening");   // no wake word needed
  assert.equal(m.tick(7 + T.happy + 0.2).voice, true);
  m.voiceOff(12);
  const off = m.tick(12.1);
  assert.equal(off.voice, false);
  assert.equal(off.state, "happy");
  assert.equal(m.tick(12 + T.happy + 0.1).state, "idle");
});

test("voice mode ends on its own when you stop talking", () => {
  const m = new Mood(0);
  m.wake(1);
  const quiet = m.tick(1 + T.listen + 0.1);
  assert.equal(quiet.state, "idle");
  assert.equal(quiet.voice, false);
});

test("Flash's cards come and go while it sleeps on; only you keep it up", () => {
  const m = new Mood(0);
  m.status({ kind: "notify", title: "Hi", text: "" }, 100);
  m.tick(100.1);
  m.tick(100 + T.card + 1);
  assert.equal(m.tick(T.sleepAfter + 1).state, "sleep");
});

test("how long before it sleeps can be set, or never", () => {
  const m = new Mood(0);
  m.sleepAfter = 60;
  assert.equal(m.tick(61).state, "sleep");
  const n = new Mood(0);
  n.sleepAfter = 0;
  assert.equal(n.tick(100000).state, "idle");
});

test("never mind after the wake word: back to idle, no smile, still sleepy", () => {
  const m = new Mood(0);
  m.wake(10);
  m.dismissed(11);
  assert.equal(m.tick(11.1).state, "idle");
  assert.equal(m.voice, false);
  assert.equal(m.tick(T.sleepAfter + 1).state, "sleep");    // the mistaken wake kept nothing up
});

test("it stays awake while Flash is working", () => {
  const m = new Mood(0);
  m.flashBusy("c1", "Build", true, false, 1);
  assert.notEqual(m.tick(T.sleepAfter + 50).state, "sleep");
  m.flashBusy("c1", "Build", false, false, T.sleepAfter + 60);
  m.tick(T.sleepAfter + 70);
  assert.equal(m.tick(T.sleepAfter * 3).state, "sleep");
});

test("Flash starting work wakes it, and it stays up until the work is done", () => {
  const m = new Mood(0);
  m.tick(T.sleepAfter + 1);
  assert.equal(m.tick(T.sleepAfter + 2).state, "sleep");
  const at = T.sleepAfter + 10;
  m.flashBusy("c9", "New chat", true, false, at);
  let s = "";
  for (let t = at; t < at + T.sleepAfter * 3; t += 0.5) s = m.tick(t).state;
  assert.notEqual(s, "sleep");                         // busy: never back to sleep
  const done = at + T.sleepAfter * 3;
  m.flashBusy("c9", "New chat", false, false, done);
  for (let t = done; t < done + T.sleepAfter * 2; t += 0.5) s = m.tick(t).state;
  assert.equal(s, "sleep");                            // done: dozes off again in time
});
