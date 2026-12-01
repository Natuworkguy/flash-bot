// The simulated robot's body, run as the firmware runs the real one (body.cpp and main.cpp): its 12 RGB
// lights in two rows of six along the base, the touch panel on top of its head, its NFC reader, its
// infrared light, its speaker's beeps, and its battery. The same glows, colours, speeds and reactions.
(function (root) {
  "use strict";
  const LEDS = 12;
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));
  // Where each light sits going round the base: the left row front to back, then the right row back to front.
  const around = (i) => (i < 6 ? i / 12 : (6 + (11 - i)) / 12);
  const rgbOf = (hex, fallback) => {
    const v = String(hex || "").trim().replace(/^#/, "");
    return /^[0-9a-f]{6}$/i.test(v) ? parseInt(v, 16) : fallback;
  };
  const GLOWS = ["off", "solid", "breathe", "spin", "flash", "rainbow"];
  const glowOf = (mode) => (GLOWS.includes(mode) ? mode : "solid");

  // --- Lights: what show() set (for a while), over the mood's own, as Body::tick works them out ---
  class Lights {
    constructor() {
      this.shown = null;          // {glow, rgb, until}
      this.moodGlow = "off"; this.moodRgb = 0;
      this.bright = 40;           // 0..100, "Lights" on the Flash Bot page
      this.speed = 1; this.phase = 0; this.last = 0;
    }
    show(glow, rgb, seconds, speed, now) {
      this.speed = clamp(Number(speed) || 1, 0.1, 4);
      this.shown = glow !== "off" || seconds > 0 ? { glow, rgb, until: seconds > 0 ? now + seconds : 0 } : null;
    }
    mood(glow, rgb) { this.moodGlow = glow; this.moodRgb = rgb; }
    // How full a "progress" glow is, 0..1: both rows fill from the front to the back.
    progress(fraction) { this.filled = clamp(Number(fraction) || 0, 0, 1); }
    brightness(percent) { const n = Number(percent); if (Number.isFinite(n)) this.bright = clamp(n, 0, 100); }
    // Each light's colour now, [r, g, b] 0..255 as sent to the LEDs.
    tick(now) {
      if (this.shown && this.shown.until && now >= this.shown.until) this.shown = null;
      this.phase += clamp(now - (this.last || now), 0, 0.25) * (this.shown ? this.speed : 1);
      this.last = now;
      const glow = this.shown ? this.shown.glow : this.moodGlow, rgb = this.shown ? this.shown.rgb : this.moodRgb;
      const r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255, ph = this.phase;
      let k = this.bright / 100;
      // The mood's own lights are a glow in the background, not a lamp; what is asked for is shown in full.
      if (!this.shown) k *= { spin: 0.3, breathe: 0.45, solid: 0.4, sweep: 0.6, progress: 0.55 }[glow] || 1;
      const out = [];
      for (let i = 0; i < LEDS; i++) {
        let level = 1, rr = r, gg = g, bb = b;
        const at = around(i);
        if (glow === "off") level = 0;
        else if (glow === "breathe") level = 0.25 + 0.75 * (0.5 + 0.5 * Math.sin(ph * 2.4));
        else if (glow === "spin") level = Math.pow(1 - (((at - ph * 0.9 + 10) % 1) + 1) % 1, 3);
        else if (glow === "flash") level = (ph * 3) % 1 < 0.5 ? 1 : 0;
        else if (glow === "progress") {
          const lit = clamp((this.filled || 0) * 6 - (i < 6 ? i : 11 - i), 0, 1);
          level = lit > 0 ? 0.12 + 0.88 * lit : 0.04;
        }
        else if (glow === "sweep") {
          const pos = (i < 6 ? i : 11 - i) / 5, d = Math.abs(pos - (ph * 1.2) % 1.6 + 0.3);
          level = 0.15 + 0.85 * Math.max(0, 1 - d * 2.5);
        } else if (glow === "rainbow") {
          const h = ((at + ph * 0.15) % 1) * 6, s = Math.floor(h), f = h - s, q = 1 - f;
          const c = [[1, f, 0], [q, 1, 0], [0, 1, f], [0, q, 1], [f, 0, 1], [1, 0, q]][s % 6];
          rr = c[0] * 255; gg = c[1] * 255; bb = c[2] * 255;
        }
        level *= k;
        out.push([rr * level, gg * level, bb * level]);
      }
      return out;
    }
  }

  // Which light reactions are on ("lights_off" on the Flash Bot page lists the ones turned off).
  const REACTIONS = ["listening", "working", "speaking", "happy", "notifications", "alarm", "petting", "cards", "remote"];
  // The mood's lights, as bodyLights() in the firmware: in its eye colour, a card's own colour when one is up.
  function moodLights(pose, eyeRgb, off, ringing) {
    const lit = (r) => !off.includes(r);
    let glow = "off", colour = eyeRgb;
    if (ringing) { if (lit("alarm")) { glow = "flash"; colour = 0xff8a3c; } }
    else if (pose.state === "listening") { if (lit("listening")) glow = "breathe"; }
    else if (pose.state === "thinking" || (pose.busy && pose.state !== "sleep")) { if (lit("working")) glow = "spin"; }
    else if (pose.state === "speaking") { if (lit("speaking")) glow = "solid"; }
    else if (pose.state === "happy") { if (lit("happy")) { glow = "sweep"; colour = 0xffc48a; } }
    else if (pose.card && lit("notifications")) {
      glow = "breathe";
      const k = pose.card.kind;
      colour = k === "done" ? 0x62c073 : k === "ask" || k === "alarm" ? 0xf2b64c : k === "warn" ? 0xe5484d
        : k === "ping" ? 0x8fb4ff : k === "hello" ? 0xf28fb0 : 0xd97757;
    }
    return { glow, colour };
  }

  // Drawing them: each LED under its frosted cover, bright where it is lit, and the light of each row thrown up
  // and out from its edge of the head (GLOW gets --gl and --gr, the two rows' colours).
  function drawLights(cells, glow, colours) {
    const sums = [[0, 0, 0], [0, 0, 0]];
    colours.forEach(([r, g, b], i) => {
      const peak = Math.max(r, g, b), lit = peak / 255;
      // An LED at low power still looks its colour, only dimmer: lift the colour, and let its glow carry the level.
      const lift = peak > 0 ? Math.min(255 / peak, 1 + 1.6 * (1 - lit)) : 0;
      const c = `${Math.round(r * lift)}, ${Math.round(g * lift)}, ${Math.round(b * lift)}`;
      cells[i].style.background = peak > 2 ? `rgb(${c})` : "";
      cells[i].style.boxShadow = peak > 2 ? `0 0 ${4 + 10 * lit}px ${1 + 3 * lit}px rgba(${c}, ${(0.3 + 0.6 * lit).toFixed(2)})` : "";
      const side = sums[i < 6 ? 0 : 1];
      side[0] += r; side[1] += g; side[2] += b;
    });
    if (!glow) return;
    let most = 0;
    sums.forEach((sum, k) => {
      const peak = Math.max(...sum) / 6;
      most = Math.max(most, peak / 255);
      const lift = peak > 0 ? 255 / peak : 0;
      glow.style.setProperty(k ? "--gr" : "--gl", peak > 1 ? `rgb(${sum.map((v) => Math.round(v / 6 * lift)).join(", ")})` : "transparent");
    });
    glow.style.opacity = Math.min(0.9, most * 2).toFixed(2);
  }

  // --- Its speaker: the firmware's short tunes, as tones ---
  let audio = null;
  function tune(notes) {
    try {
      audio = audio || new AudioContext();
      let t = audio.currentTime + 0.01;
      for (const [hz, len] of notes) {
        const o = audio.createOscillator(), g = audio.createGain();
        o.type = "square"; o.frequency.value = hz;
        g.gain.setValueAtTime(0, t); g.gain.linearRampToValueAtTime(0.05, t + 0.005); g.gain.setValueAtTime(0.05, t + len - 0.02); g.gain.linearRampToValueAtTime(0, t + len);
        o.connect(g); g.connect(audio.destination); o.start(t); o.stop(t + len + 0.01);
        t += len + 0.03;
      }
    } catch (_) { /* no sound here */ }
  }
  const TUNES = { card: [[1760, 0.05], [2349, 0.07]], alarm: [[1568, 0.12], [0, 0.06], [1568, 0.12], [0, 0.06], [1568, 0.12]], low: [[880, 0.12], [660, 0.18]] };

  // --- The touch panel on top of its head: three zones front to back, read as the firmware reads them ---
  // Dragging away from you across the top of its head is front to back (it loves it); toward you, against
  // the grain; a hand resting there a while is a hold; a quick touch is a tap.
  function touchPanel(el, on) {
    let down = null, held = 0;
    el.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      el.setPointerCapture(e.pointerId);
      down = { y: e.clientY, at: performance.now(), done: false };
      el.classList.add("touched");
      held = setTimeout(() => { if (down && !down.done) { down.done = true; on("hold"); } }, 1200);
    });
    el.addEventListener("pointermove", (e) => {
      if (!down || down.done) return;
      const dy = e.clientY - down.y;
      el.style.setProperty("--at", `${clamp(50 + dy, 0, 100)}%`);
      if (Math.abs(dy) > 28) { down.done = true; clearTimeout(held); on(dy < 0 ? "forward" : "back"); }
    });
    const up = () => {
      if (!down) return;
      clearTimeout(held);
      if (!down.done && performance.now() - down.at < 600) on("tap");
      down = null;
      el.classList.remove("touched");
      el.style.removeProperty("--at");
    };
    el.addEventListener("pointerup", up);
    el.addEventListener("pointercancel", up);
  }

  // --- Its battery: drains while it's awake, slower asleep, fills on USB-C ---
  class Battery {
    constructor(level = 100, charging = false) { this.level = level; this.charging = charging; this.last = 0; }
    tick(now, asleep) {
      const dt = clamp(now - (this.last || now), 0, 5); this.last = now;
      // About two and three quarter hours awake on its own battery, an hour and a half to fill.
      this.level = clamp(this.level + (this.charging ? dt / 54 : -dt / (asleep ? 400 : 100)), 0, 100);
      return this.level;
    }
    get volts() { return +(3.3 + 0.9 * this.level / 100 + (this.charging ? 0.15 : 0)).toFixed(2); }
  }

  root.SimBody = { Lights, moodLights, drawLights, tune, TUNES, touchPanel, Battery, rgbOf, glowOf, REACTIONS, LEDS };
})(typeof window !== "undefined" ? window : globalThis);
