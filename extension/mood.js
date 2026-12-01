// Flash Bot's moods: what it feels, where it looks, and what it shows,
// from what Flash and the room tell it. The simulator runs this file as
// it is; the robot's firmware (firmware/src/mood.cpp) does the same, step
// for step, so the two behave alike. docs/behavior.md says it in words.
"use strict";

(function (root) {
  // How long things last, in seconds.
  const T = {
    sleepAfter: 5 * 60,   // nothing happening: it dozes off
    card: 7,              // a status or notification card stays up
    ask: 30,              // a question Flash is waiting on stays up longer
    listen: 8,            // woken, it waits this long for you to speak
    happy: 2.2,           // the little smile after a reply or a "done"
    glance: 1.6,          // a status update: a quick look up
    yawn: 1.4,            // waking up from sleep
  };
  const STATES = ["sleep", "waking", "idle", "listening", "thinking", "speaking", "alert", "happy"];

  // A seeded wobble, so idle drifting looks alive but is the same in tests.
  const wobble = (t, seed) => Math.sin(t * 0.37 + seed) * 0.6 + Math.sin(t * 0.91 + seed * 2.1) * 0.4;

  class Mood {
    constructor(now = 0) {
      this.state = "idle";
      this.since = now;
      this.lastActive = now;
      this.cards = [];        // waiting to be shown: {kind, title, text}
      this.card = null;       // showing now
      this.cardUntil = 0;
      this.emoteAt = -1; this.emoteName = ""; this.emoteFor = 0;
      this.after = "idle";    // where it goes back to once a card or smile is done
      this.face = null;       // where you are in its camera, -1..1 each way, or null
      this.level = 0;         // how loud it is speaking, 0..1
      this.busy = new Map();  // chats Flash is working in: id -> title
      this.nextBlink = now + 2.5;
      this.blinkAt = -1;
      this.voice = false;     // voice mode: after each reply it listens again, until "voice off"
      this.sleepAfter = T.sleepAfter;  // seconds with nothing from you before it sleeps; 0 never
    }

    // ACTIVE: something you did, which puts off sleep. Flash's cards are not: they come and go
    // while it sleeps on.
    _to(state, now, active = true) { this.state = state; this.since = now; if (active) this.lastActive = now; }

    // --- What happens ------------------------------------------------------

    // Your wake word: straight to listening, even from asleep. It is listening from that
    // moment, so it shows it then (its dot), instead of stretching first.
    // A wake that comes to nothing does not keep it up: what you say after it does.
    wake(now) {
      this.voice = true;
      this._to("listening", now, false);
    }

    // A touch on its head: awake, and a happy wiggle.
    touch(now) {
      if (this.state === "sleep") { this._to("waking", now); this.after = "idle"; return; }
      this._to("happy", now); this.after = "idle";
    }

    // You finished speaking and Flash is on it.
    heard(now) { this._to("thinking", now); }

    // Flash's reply, being said aloud: LEVEL is how loud, frame by frame.
    speaking(level, now) {
      if (this.state !== "speaking") this._to("speaking", now);
      this.level = Math.max(0, Math.min(1, level));
      this.lastActive = now;
    }

    // Done speaking: a smile, then idle.
    // Done speaking: a smile, then idle, or in voice mode, listening again.
    spoke(now) { this.level = 0; this._to("happy", now); this.after = this.voice ? "listening" : "idle"; }

    // Nobody spoke after the wake word.
    gaveUp(now) { this.voice = false; this._to("idle", now, false); }

    // Woken by mistake ("never mind" first): straight back, no smile, nothing said.
    dismissed(now) { this.voice = false; this._to("idle", now, false); }

    // "Voice off": voice mode ends, with a smile.
    voiceOff(now) { this.voice = false; this._to("happy", now); this.after = "idle"; }

    // Flash started or finished work in a chat. MINE: the chat the bot is
    // talking in (its own thinking face covers that).
    flashBusy(chat, title, busy, mine, now) {
      const was = this.busy.has(chat);
      if (busy) this.busy.set(chat, title || "a chat"); else this.busy.delete(chat);
      // Flash starting on something wakes it, and it stays up until that is done.
      if (busy && !this.held) {
        this.lastActive = now;
        if (this.state === "sleep") { this._to("waking", now); this.after = "idle"; }
      }
      if (mine) return;
      if (busy && !was) this.status({ kind: "status", title: "Working on it", text: title || "" }, now);
      if (!busy && was) this.status({ kind: "done", title: "Done", text: title || "" }, now);
    }

    // A status update or a notification: it looks up and shows it.
    status(card, now) {
      this.cards.push({ kind: card.kind || "notify", title: String(card.title || ""), text: String(card.text || ""), askId: String(card.askId || ""), through: !!card.through });
    }

    // The question from Flash it shows now, to answer from here: its id, or "".
    asking() { return this.state === "alert" && this.card && this.card.askId ? this.card.askId : ""; }

    // Focusing: Flash's news waits (a question from Flash still shows: it's waiting on you), and comes after.
    setFocus(on) { this.focus = !!on; }

    // Answered (here or anywhere else): its card goes, and any copy of it waiting.
    answered(id, now) {
      if (!id) return;
      this.cards = this.cards.filter((c) => c.askId !== id);
      if (this.card && this.card.askId === id) this.cardUntil = now;
    }

    // Where you are in its camera, or null when it can't see you.
    sees(face) { this.face = face; }

    // --- Time passing ----------------------------------------------------

    // Where it is at time NOW: what to draw and where to point its head.
    tick(now) {
      const age = now - this.since;
      // A card waiting, and nothing more important going on: show it.
      // Focusing, only a question from Flash comes through; the rest wait their turn.
      const next = this.focus ? this.cards.findIndex((c) => c.askId || c.through) : this.cards.length ? 0 : -1;
      if (!this.card && next >= 0 && !["listening", "speaking"].includes(this.state)) {
        this.card = this.cards.splice(next, 1)[0];
        // A question it can answer stays up a while longer: Flash is waiting on it.
        const long = this.card.askId ? T.ask * 4 : this.card.kind === "ask" ? T.ask : this.card.kind === "status" ? T.glance + 2 : T.card;
        this.cardUntil = now + long;
        this.cardAt = now;
        if (this.state !== "alert") { this.after = this.state === "sleep" && !this.busy.size ? "sleep" : this.state === "thinking" ? "thinking" : "idle"; this._to("alert", now, false); }
      }
      if (this.state === "alert" && now >= this.cardUntil) {
        this.card = null;
        if (this.cards.length && !this.focus) return this.tick(now);
        this._to(this.after, now, false);
      }
      if (this.state === "waking" && age >= T.yawn) this._to(this.after, now);
      if (this.state === "happy" && age >= T.happy) this._to(this.after, now);
      if (this.state === "listening" && age >= T.listen) { this.voice = false; this._to("idle", now); }
      // Never off to sleep while Flash is working on something.
      if (this.state === "idle" && !this.busy.size && this.sleepAfter > 0 && now - this.lastActive >= this.sleepAfter) this._to("sleep", now, false);
      return this.pose(now);
    }

    // A face or gesture for a while (SECONDS, or as long as that one takes), as the robot does.
    emote(name, now, seconds = 0) {
      this.customAt = -1;   // a face asked for ends an emote of Flash's
      if (this.state === "sleep") this._to("idle", now);
      this.lastActive = now;
      if (name === "happy") { this._to("happy", now); this.after = "idle"; return; }
      this.emoteName = name; this.emoteAt = now; this.emoteFor = Math.min(30, Math.max(0, seconds));
    }

    // An emote Flash made: STEPS one after another (a face, a head move, wobble and bob), 30 s at most, as the firmware.
    play(steps, now) {
      this.custom = []; let total = 0;
      for (const st of (steps || []).slice(0, 12)) {
        if (total >= 30) break;
        const secs = Math.min(Math.max(0.1, Number(st.seconds) || 1), 30 - total);
        this.custom.push({ ...st, seconds: secs }); total += secs;
      }
      if (!this.custom.length) return;
      this.customAt = now; this.emoteAt = -1;
      if (this.state === "sleep") this._to("idle", now);
      this.lastActive = now;
    }
    // Which step of it is playing now, or -1.
    playing(now) {
      if (!(this.customAt >= 0) || now < this.customAt) return -1;
      let at = this.customAt;
      for (let i = 0; i < (this.custom || []).length; i++) { at += this.custom[i].seconds; if (now < at) return i; }
      return -1;
    }

    // What it looks like now: the face, and where the head points.
    pose(now) {
      const s = this.state, age = now - this.since;
      // Blinks: every few seconds, awake; never asleep.
      if (s !== "sleep" && now >= this.nextBlink) { this.blinkAt = now; this.nextBlink = now + 2.5 + ((now * 7.13) % 3.5); }
      const blinking = this.blinkAt >= 0 && now - this.blinkAt < 0.14;
      let gx = 0, gy = 0, yaw = 0, pitch = 0, eyes = "open", mouth = "smile";
      if (s === "sleep") {
        eyes = "closed"; mouth = "sleep"; pitch = -5;
      } else if (s === "waking") {
        eyes = age < T.yawn * 0.6 ? "sleepy" : "open"; mouth = age < T.yawn * 0.6 ? "yawn" : "smile"; pitch = -5 + 5 * Math.min(1, age / T.yawn);
      } else if (s === "listening" || s === "speaking") {
        // Looking at you: the head turns toward your face, the eyes follow it closely.
        if (this.face) { gx = this.face.x; gy = this.face.y; yaw = this.face.x * 25; pitch = -this.face.y * 15; }
        eyes = "wide"; mouth = s === "speaking" ? "talk" : "listen";
      } else if (s === "thinking") {
        gx = 0.55; gy = -0.55; eyes = "open"; mouth = "hmm"; yaw = 6; pitch = 4 + Math.sin(now * 2) * 1.5;
      } else if (s === "alert") {
        // Looks up at you and shows the card; a little hop when it arrives.
        gy = -0.35; eyes = this.card && this.card.kind === "done" ? "happy" : "wide"; mouth = this.card && this.card.kind === "ask" ? "o" : "smile";
        pitch = 14 + (age < 0.35 ? Math.sin(age / 0.35 * Math.PI) * 6 : 0);
      } else if (s === "happy") {
        eyes = "happy"; mouth = "grin"; yaw = Math.sin(age * 12) * 8 * Math.max(0, 1 - age / T.happy);
      } else {
        // Idle: drifting, a little sway, now and then a look around.
        gx = wobble(now * 0.6, 1) * 0.5; gy = wobble(now * 0.5, 4) * 0.25;
        yaw = wobble(now * 0.15, 7) * 10; pitch = wobble(now * 0.12, 3) * 3;
      }
      // A face asked for, for a moment: the same faces and times as the firmware's.
      if (s !== "sleep" && this.emoteAt >= 0) {
        const e = now - this.emoteAt, n = this.emoteName, d = (x) => (this.emoteFor > 0 ? this.emoteFor : x);
        if (n === "surprised" && e < 2) { eyes = "wide"; mouth = "o"; pitch += 4; }
        else if (n === "sleepy" && e < 2.5) { eyes = "sleepy"; mouth = "yawn"; }
        else if (n === "nod" && e < 1.4) pitch = Math.max(pitch, 12) - Math.abs(Math.sin(e * 9)) * 14 * (1 - e / 1.6);
        else if (n === "shake" && e < 1.4) { yaw += Math.sin(e * 14) * 14 * (1 - e / 1.4); mouth = "hmm"; }
        else if (n === "sad" && e < d(3.5)) { eyes = "sad"; mouth = "frown"; pitch -= 8; gy = 0.5; }
        else if (n === "angry" && e < d(3)) { eyes = "angry"; mouth = "frown"; }
        else if (n === "love" && e < d(3.5)) { eyes = "heart"; mouth = "grin"; pitch += 3 + Math.sin(e * 3) * 2; }
        else if (n === "wink" && e < d(1.6)) { eyes = "wink"; mouth = "grin"; yaw += 4; }
        else if (n === "confused" && e < d(3)) { eyes = "squint"; mouth = "hmm"; yaw += 6; pitch += 3; }
        else if (n === "excited" && e < d(2.5)) { eyes = "happy"; mouth = "grin"; pitch += Math.abs(Math.sin(e * 9)) * 7; }
        else this.emoteAt = -1;
      }
      const k = s !== "sleep" ? this.playing(now) : -1;
      if (k >= 0) {
        const st = this.custom[k], prev = k ? this.custom[k - 1] : {};
        let start = this.customAt; for (let i = 0; i < k; i++) start += this.custom[i].seconds;
        const e = now - start, f0 = Math.min(1, e / 0.3), f = f0 * f0 * (3 - 2 * f0), hz = Number(st.hz) || 2;
        const py = Number(prev.yaw) || 0, pp = Number(prev.pitch) || 0;
        yaw += py + ((Number(st.yaw) || 0) - py) * f + (Number(st.wobble) || 0) * Math.sin(e * hz * 2 * Math.PI);
        pitch += pp + ((Number(st.pitch) || 0) - pp) * f + (Number(st.bob) || 0) * Math.abs(Math.sin(e * hz * Math.PI));
        if (st.eyes) eyes = st.eyes;
        if (st.mouth) mouth = st.mouth;
        if (st.gaze_x !== undefined || st.gaze_y !== undefined) { gx = Number(st.gaze_x) || 0; gy = Number(st.gaze_y) || 0; }
      }
      const blinks = eyes === "open" || eyes === "wide" || eyes === "sleepy";
      return {
        state: s, eyes: blinking && blinks ? "blink" : eyes, mouth, gaze: { x: gx, y: gy },
        level: this.level, head: { yaw, pitch }, card: this.state === "alert" ? this.card : null,
        cardAge: this.card ? now - (this.cardAt || now) : 0,
        cardLeft: this.card ? Math.max(0, Math.min(1, (this.cardUntil - now) / Math.max(.1, this.cardUntil - (this.cardAt || now)))) : 0,
        waiting: this.cards.length,
        busy: this.busy.size, voice: this.voice && s !== "sleep", t: now,
      };
    }
  }

  const api = { Mood, T, STATES };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.FlashBotMood = api;
})(typeof window !== "undefined" ? window : globalThis);
