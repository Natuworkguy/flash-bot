// Flash Bot's face, drawn on its 320 x 240 screen: two pill eyes
// and a small mouth, with a card that slides up to show what
// Flash is doing. The firmware (firmware/src/face.cpp) draws the same
// shapes with the same numbers.
"use strict";

(function (root) {
  const W = 320, H = 240;
  const C = {
    bg: "#141413", eye: "#f5f4ef",
    mouth: "#f5f4ef", card: "#30302e", cardText: "#f5f4ef", cardSub: "#c3c0b6", accent: "#d97757",
    done: "#62c073", ask: "#f2b64c",
  };

  // Its eye colour: the colour of its two pills. Cream by default.
  let iris = "#f5f4ef";
  function setEyes(hex) {
    const v = String(hex || "").trim().replace(/^#/, "");
    if (/^[0-9a-f]{6}$/i.test(v)) iris = "#" + v.toLowerCase();
  }

  // How the screen looks as a whole, as the robot draws it (firmware/src/screen.cpp): its corners
  // rounded off in black (RADIUS pixels, 0 square), and black in place of its dark grey background.
  const look = { corners: 0, black: false };
  function setScreen(corners, black) {
    if (corners !== undefined) look.corners = Math.max(0, Math.min(60, Math.round(+corners || 0)));
    if (black !== undefined) look.black = black === true || black === "true";
  }
  const bg = () => (look.black ? "#000000" : C.bg);

  function draw(ctx, pose) {
    const t = pose.t || 0;
    ctx.save();
    ctx.fillStyle = bg();
    ctx.fillRect(0, 0, W, H);
    // With a card up, the face moves up to make room for it.
    const lift = pose.card ? -30 * ease((pose.cardAge ?? 1) / .32) : 0;
    const breathe = pose.state === "sleep" ? Math.sin(t * 1.1) * 2.5 : Math.sin(t * 1.6) * 1;
    const cy = 104 + lift + breathe;
    const gx = pose.gaze.x * 10, gy = pose.gaze.y * 9;
    eye(ctx, 160 - 42, cy + 8, pose, gx, gy);
    eye(ctx, 160 + 42, cy + 8, pose, gx, gy);
    if (pose.state === "listening") listening(ctx, 160, cy + 50, pose, t);
    else mouth(ctx, 160, cy + 50, pose, t);
    if (pose.state === "sleep") zzz(ctx, t);
    if (pose.state === "thinking") dots(ctx, t, cy);
    if (pose.state === "listening") ring(ctx, t, cy);
    if (pose.card) card(ctx, pose.card, t, pose);
    if (pose.busy && pose.state !== "thinking" && !pose.card) spinner(ctx, t, pose.voice ? 20 : 300);
    if (pose.voice) mic(ctx, t);
    if (look.corners) {
      ctx.fillStyle = "#000000";
      ctx.beginPath();
      ctx.rect(0, 0, W, H);
      ctx.roundRect(0, 0, W, H, look.corners);
      ctx.fill("evenodd");
    }
    ctx.restore();
  }

  // Two upright pills in its eye colour, solid, no pupils: the whole eye moves as it looks around. They squash to blink, and curve shut to sleep.
  function eye(ctx, x, y, pose, gx, gy) {
    const kind = pose.eyes;
    ctx.fillStyle = iris;
    ctx.strokeStyle = iris;
    ctx.lineCap = "round";
    const ex = x + gx * 1.6, ey = y + gy * 1.3;
    if (kind === "closed") {
      // Shut: a little smile-shaped curve.
      ctx.lineWidth = 5;
      ctx.beginPath();
      ctx.arc(x, y - 2, 11, 0.22 * Math.PI, 0.78 * Math.PI);
      ctx.stroke();
      return;
    }
    const side = x < 160 ? -1 : 1;
    if (kind === "dizzy") {
      // Spirals, turning, as the firmware draws them.
      ctx.lineWidth = 3.5;
      ctx.beginPath();
      const turn = pose.t * 6 * side;
      for (let i = 0; i <= 60; i++) {
        const a = turn + (i / 60) * Math.PI * 5, r = 2 + (i / 60) * 15;
        const px = ex + Math.cos(a) * r, py = ey + Math.sin(a) * r;
        if (i) ctx.lineTo(px, py); else ctx.moveTo(px, py);
      }
      ctx.stroke();
      return;
    }
    if (kind === "heart") {
      // A heart for an eye.
      const r = 11 * (1 + Math.sin(pose.t * 7) * 0.06);
      ctx.fillStyle = "#ff5a7a";
      ctx.beginPath();
      ctx.arc(ex - r * 0.9, ey - r * 0.5, r, 0, Math.PI * 2);
      ctx.arc(ex + r * 0.9, ey - r * 0.5, r, 0, Math.PI * 2);
      ctx.fill();
      ctx.beginPath();
      ctx.moveTo(ex - r * 1.85, ey - r * 0.15); ctx.lineTo(ex + r * 1.85, ey - r * 0.15); ctx.lineTo(ex, ey + r * 2);
      ctx.fill();
      return;
    }
    if (kind === "sad" || kind === "angry") {
      // A lid across the top, sloping down to the outside (sad) or the inside (angry).
      pill(ctx, x + gx, y + gy + 4, 1, 0.9);
      const cx = x + gx, cy = y + gy + 4, inX = cx - side * 22, outX = cx + side * 22, sad = kind === "sad";
      ctx.fillStyle = bg();
      ctx.beginPath();
      ctx.moveTo(inX, cy - 40); ctx.lineTo(outX, cy - 40);
      ctx.lineTo(outX, sad ? cy + 2 : cy - 24); ctx.lineTo(inX, sad ? cy - 24 : cy + 2);
      ctx.fill();
      return;
    }
    if (kind === "squint") {
      pill(ctx, x + gx, y + gy, side < 0 ? 0.9 : 1.08, side < 0 ? 0.4 : 1);
      return;
    }
    if (kind === "happy" || (kind === "wink" && side > 0)) {
      // ^ ^
      ctx.lineWidth = 5;
      ctx.beginPath();
      ctx.arc(x, y + 10, 12, 1.22 * Math.PI, 1.78 * Math.PI);
      ctx.stroke();
      return;
    }
    const squash = kind === "blink" ? 0.12 : kind === "sleepy" ? 0.45 : 1;
    pill(ctx, ex, ey + (kind === "sleepy" ? 10 : 0), kind === "wide" ? 1.08 : 1, squash);
  }

  // The eye's shape, the same numbers as the firmware's: a pill, LEAN radians off upright (0:
  // straight up), its round ends R_TOP and R_BOTTOM wide, LENGTH apart.
  const LEAN = 0, R_TOP = 14, R_BOTTOM = 14, LENGTH = 32;
  function pill(ctx, x, y, size, squash) {
    const r1 = R_BOTTOM * size, r2 = R_TOP * size, h = LENGTH * size;
    const ux = Math.sin(LEAN), uy = -Math.cos(LEAN);
    ctx.save();
    ctx.translate(x, y);
    ctx.scale(1, squash);
    ctx.beginPath();
    // Circles all along it: their outline is the pill.
    for (let i = 0; i <= 40; i++) {
      const f = i / 40, along = -h / 2 + h * f, r = r1 + (r2 - r1) * f;
      ctx.moveTo(along * ux + r, along * uy);
      ctx.arc(along * ux, along * uy, r, 0, Math.PI * 2);
    }
    ctx.fill();
    ctx.restore();
  }

  // Listening: a dot where its mouth is, in its eye colour, swelling as you speak.
  function listening(ctx, x, y, pose, t) {
    ctx.fillStyle = iris;
    ctx.beginPath();
    ctx.arc(x, y, 6 + (pose.level || 0) * 5 + Math.sin(t * 4) * 0.6, 0, Math.PI * 2);
    ctx.fill();
  }

  function mouth(ctx, x, y, pose, t) {
    ctx.strokeStyle = C.mouth;
    ctx.fillStyle = C.mouth;
    ctx.lineWidth = 5;
    ctx.lineCap = "round";
    ctx.beginPath();
    switch (pose.mouth) {
      case "talk": {
        const open = 3 + pose.level * 15;
        ctx.ellipse(x, y, 11, open, 0, 0, Math.PI * 2);
        ctx.fill();
        return;
      }
      case "o": case "listen":
        ctx.ellipse(x, y, pose.mouth === "o" ? 7 : 5, pose.mouth === "o" ? 8 : 5, 0, 0, Math.PI * 2);
        ctx.fill();
        return;
      case "yawn":
        ctx.ellipse(x, y + 2, 10, 13, 0, 0, Math.PI * 2);
        ctx.fill();
        return;
      case "grin":
        ctx.arc(x, y - 9, 13, 0.2 * Math.PI, 0.8 * Math.PI);
        ctx.stroke();
        return;
      case "frown":
        ctx.arc(x, y + 9, 10, 1.25 * Math.PI, 1.75 * Math.PI);
        ctx.stroke();
        return;
      case "hmm":
        ctx.moveTo(x - 7, y); ctx.lineTo(x + 7, y);
        ctx.stroke();
        return;
      case "sleep":
        ctx.arc(x, y - 2, 6, 0.2 * Math.PI, 0.8 * Math.PI);
        ctx.stroke();
        return;
      default:
        // A small smile.
        ctx.arc(x, y - 7, 9, 0.25 * Math.PI, 0.75 * Math.PI);
        ctx.stroke();
    }
  }

  function zzz(ctx, t) {
    ctx.fillStyle = C.cardSub;
    for (let i = 0; i < 3; i++) {
      const p = ((t * 0.35 + i / 3) % 1);
      ctx.globalAlpha = Math.sin(p * Math.PI);
      ctx.font = `600 ${12 + p * 12}px ui-sans-serif, system-ui, sans-serif`;
      ctx.fillText("z", 238 + p * 40, 70 - p * 50);
    }
    ctx.globalAlpha = 1;
  }

  function dots(ctx, t, cy) {
    // A thought bubble up to the right.
    ctx.fillStyle = C.card;
    ctx.beginPath(); ctx.ellipse(266, cy - 66, 34, 18, 0, 0, Math.PI * 2); ctx.fill();
    ctx.beginPath(); ctx.arc(236, cy - 40, 5, 0, Math.PI * 2); ctx.fill();
    for (let i = 0; i < 3; i++) {
      const up = Math.max(0, Math.sin(t * 6 - i * 0.8)) * 4;
      ctx.fillStyle = C.eye;
      ctx.beginPath(); ctx.arc(252 + i * 14, cy - 66 - up, 4, 0, Math.PI * 2); ctx.fill();
    }
  }

  function ring(ctx, t, cy) {
    // Listening: little sound waves at the sides of the face.
    ctx.strokeStyle = C.accent;
    ctx.lineWidth = 3;
    for (const side of [-1, 1]) {
      for (let i = 0; i < 2; i++) {
        const p = (t * 1.4 + i * 0.5) % 1;
        ctx.globalAlpha = 1 - p;
        ctx.beginPath();
        ctx.arc(160 + side * 128, cy + 10, 8 + p * 14, side < 0 ? 0.65 * Math.PI : -0.35 * Math.PI, side < 0 ? 1.35 * Math.PI : 0.35 * Math.PI);
        ctx.stroke();
      }
    }
    ctx.globalAlpha = 1;
  }

  // Voice mode is on: a small mic in the top right, glowing softly. Say "voice off" to end it.
  function mic(ctx, t) {
    const x = 300, y = 20;
    ctx.globalAlpha = 0.6 + 0.4 * Math.sin(t * 3);
    ctx.fillStyle = C.accent;
    ctx.strokeStyle = C.accent;
    ctx.lineWidth = 2;
    ctx.lineCap = "round";
    ctx.beginPath(); ctx.roundRect(x - 3.5, y - 9, 7, 12, 3.5); ctx.fill();
    ctx.beginPath(); ctx.arc(x, y - 1, 6.5, 0.1 * Math.PI, 0.9 * Math.PI); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(x, y + 5.5); ctx.lineTo(x, y + 9); ctx.stroke();
    ctx.globalAlpha = 1;
  }

  function spinner(ctx, t, x = 300) {
    // Flash is working in some chat: a small arc in the corner.
    ctx.strokeStyle = C.accent;
    ctx.lineWidth = 3;
    ctx.beginPath();
    ctx.arc(x, 20, 8, t * 5, t * 5 + 1.4 * Math.PI);
    ctx.stroke();
  }

  function wrap(ctx, text, width, lines) {
    const words = String(text).split(/\s+/).filter(Boolean), out = [];
    let line = "";
    for (const w of words) {
      const next = line ? line + " " + w : w;
      if (ctx.measureText(next).width > width && line) { out.push(line); line = w; } else line = next;
      if (out.length === lines) break;
    }
    if (out.length < lines && line) out.push(line);
    if (out.length === lines && words.join(" ").length > out.join(" ").length) out[lines - 1] = out[lines - 1].replace(/\s*\S*$/, "") + "…";
    return out;
  }

  // Each kind of card: its colour, and the little picture in its badge.
  const KINDS = {
    notify: C.accent, done: C.done, ask: C.ask, status: C.accent, ping: "#8fb4ff", hello: "#f28fb0",
    alarm: C.ask, warn: "#e5484d",
  };
  const ease = (k) => 1 - Math.pow(1 - Math.min(1, Math.max(0, k)), 3);
  function mixHex(a, b, k) {
    const p = (h) => [1, 3, 5].map((i) => parseInt(h.slice(i, i + 2), 16));
    const A = p(a), B = p(b);
    return "#" + A.map((v, i) => Math.round(B[i] + (v - B[i]) * k).toString(16).padStart(2, "0")).join("");
  }

  // The badge's picture, in COLOUR, centred on X, Y.
  function glyph(ctx, kind, x, y, colour, t) {
    ctx.save();
    ctx.strokeStyle = colour; ctx.fillStyle = colour; ctx.lineWidth = 2.5; ctx.lineCap = "round"; ctx.lineJoin = "round";
    const line = (pts) => { ctx.beginPath(); pts.forEach(([a, b], i) => (i ? ctx.lineTo(a, b) : ctx.moveTo(a, b))); ctx.stroke(); };
    if (kind === "done") line([[x - 6, y], [x - 2, y + 5], [x + 7, y - 5]]);
    else if (kind === "ask") {
      ctx.beginPath(); ctx.arc(x, y - 3, 5, 1.1 * Math.PI, 2.4 * Math.PI); ctx.stroke();
      line([[x + 2, y + 1], [x, y + 3]]);
      ctx.beginPath(); ctx.arc(x, y + 8, 1.8, 0, 7); ctx.fill();
    } else if (kind === "warn") {
      line([[x, y - 7], [x, y + 2]]);
      ctx.beginPath(); ctx.arc(x, y + 7, 1.8, 0, 7); ctx.fill();
    } else if (kind === "status") {
      const a = t * 5;
      ctx.beginPath(); ctx.arc(x, y, 7, a, a + 1.4 * Math.PI); ctx.stroke();
    } else if (kind === "ping") {
      ctx.beginPath(); ctx.arc(x, y, 3.2, 0, 7); ctx.stroke();
      ctx.beginPath(); ctx.arc(x, y, 7.5, 0.25 * Math.PI, 1.95 * Math.PI); ctx.stroke();
      line([[x + 3.2, y - 1], [x + 3.2, y + 2.5], [x + 7.5, y + 2.5]]);
    } else if (kind === "hello") {
      // a heart
      const r = 3.6;
      ctx.beginPath(); ctx.arc(x - r * .9, y - r * .4, r, 0, 7); ctx.arc(x + r * .9, y - r * .4, r, 0, 7); ctx.fill();
      ctx.beginPath(); ctx.moveTo(x - r * 1.85, y - r * .1); ctx.lineTo(x + r * 1.85, y - r * .1); ctx.lineTo(x, y + r * 1.9); ctx.fill();
    } else if (kind === "alarm") {
      ctx.beginPath(); ctx.arc(x, y + 1, 7, 0, 7); ctx.stroke();
      line([[x, y - 2], [x, y + 1], [x + 3, y + 3]]);
    } else {
      // a bell
      ctx.beginPath();
      ctx.moveTo(x - 7, y + 4); ctx.quadraticCurveTo(x - 5, y + 1, x - 5, y - 2);
      ctx.arc(x, y - 2, 5, Math.PI, 0); ctx.lineTo(x + 5, y + 1); ctx.quadraticCurveTo(x + 5, y + 2, x + 7, y + 4); ctx.closePath(); ctx.fill();
      ctx.beginPath(); ctx.arc(x, y + 6, 2.2, 0, 7); ctx.fill();
    }
    ctx.restore();
  }

  // A card for what Flash says: it slides up from the bottom, a coloured badge for what kind it is, its title and
  // two lines, a thin line along its foot running down as its time goes, and "+2" when more wait behind it.
  function card(ctx, c, t, pose = {}) {
    const colour = KINDS[c.kind] || C.accent;
    ctx.save();
    ctx.font = "13px ui-sans-serif, system-ui, sans-serif";
    const lines = c.text ? wrap(ctx, c.text, 300 - 58 - 14, 2) : [];
    // one line or none: a shorter card, sitting as low
    // A question it can answer has its two buttons under the words.
    const answerable = !!c.askId, BTN = 40;
    const x = 10, w = 300, h = (lines.length > 1 ? 78 : lines.length ? 64 : 52) + (answerable ? BTN + 8 : 0), rest = H - 8 - h;
    const y = rest + (1 - ease((pose.cardAge ?? 1) / .32)) * (h + 16);
    ctx.fillStyle = C.card;
    ctx.beginPath(); ctx.roundRect(x, y, w, h, 18); ctx.fill();
    ctx.strokeStyle = "#3d3d3a"; ctx.lineWidth = 1;
    ctx.beginPath(); ctx.roundRect(x + .5, y + .5, w - 1, h - 1, 17.5); ctx.stroke();
    // the badge
    // The words and the badge centred in the card: above the time line, where it has one, or in the middle of it
    // ("Working on it" stays up until the work is done, so has none).
    const timed = c.kind !== "status", room = h - (timed ? 8 : 0) - (answerable ? BTN + 8 : 0), CAP = 11;
    const block = CAP + 3 + (lines.length ? 19 + (lines.length - 1) * 16 : 0);
    const top = y + (room - block) / 2 + CAP;
    const bx = x + 30, by = y + room / 2;
    ctx.fillStyle = mixHex(colour, C.card, .22);
    ctx.beginPath(); ctx.arc(bx, by, 17, 0, 7); ctx.fill();
    glyph(ctx, c.kind, bx, by, colour, t);
    // the words
    const tx = x + 58, tw = w - 58 - 14 - (pose.waiting ? 30 : 0);
    ctx.fillStyle = C.cardText;
    ctx.font = "600 15px ui-sans-serif, system-ui, sans-serif";
    ctx.fillText(wrap(ctx, c.title || "Flash", tw, 1)[0] || "", tx, top);
    ctx.fillStyle = C.cardSub;
    ctx.font = "13px ui-sans-serif, system-ui, sans-serif";
    lines.forEach((line, i) => ctx.fillText(line, tx, top + 19 + i * 16));
    // more waiting
    if (pose.waiting) {
      const label = "+" + pose.waiting;
      ctx.font = "600 12px ui-sans-serif, system-ui, sans-serif";
      const pw = ctx.measureText(label).width + 14;
      ctx.fillStyle = "#3d3d3a";
      ctx.beginPath(); ctx.roundRect(x + w - 12 - pw, y + 12, pw, 20, 10); ctx.fill();
      ctx.fillStyle = C.cardSub;
      ctx.fillText(label, x + w - 12 - pw + 7, y + 26);
    }
    if (answerable) {
      const by2 = y + room + 2, bw = (w - 30) / 2;
      boxes.deny = [x + 10, by2, bw, BTN]; boxes.allow = [x + 20 + bw, by2, bw, BTN];
      ctx.fillStyle = "#3d3d3a"; ctx.beginPath(); ctx.roundRect(...boxes.deny, 12); ctx.fill();
      ctx.fillStyle = "#3fa85a"; ctx.beginPath(); ctx.roundRect(...boxes.allow, 12); ctx.fill();
      ctx.font = "600 14px ui-sans-serif, system-ui, sans-serif"; ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.fillStyle = C.cardText; ctx.fillText("Don't", boxes.deny[0] + bw / 2, by2 + BTN / 2 + 1);
      ctx.fillStyle = "#ffffff"; ctx.fillText("Allow", boxes.allow[0] + bw / 2, by2 + BTN / 2 + 1);
      ctx.textAlign = "start"; ctx.textBaseline = "alphabetic";
    } else boxes.deny = boxes.allow = null;
    // its time running down
    if (pose.cardLeft != null && timed) {
      const len = (w - 44) * pose.cardLeft;
      ctx.strokeStyle = mixHex(colour, C.card, .55); ctx.lineWidth = 2; ctx.lineCap = "round";
      ctx.beginPath(); ctx.moveTo(x + 22, y + h - 4); ctx.lineTo(x + 22 + Math.max(0, len), y + h - 4); ctx.stroke();
    }
    ctx.restore();
  }

  // Where a question's buttons were drawn last, for a tap on its screen: "y" (Allow), "n" (Don't), or "".
  const boxes = { allow: null, deny: null };
  function answerAt(px, py) {
    const inside = (b) => b && px >= b[0] - 4 && px < b[0] + b[2] + 4 && py >= b[1] - 6 && py < b[1] + b[3] + 6;
    return inside(boxes.allow) ? "y" : inside(boxes.deny) ? "n" : "";
  }

  const api = { draw, setEyes, setScreen, answerAt, W, H, C, KINDS };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.FlashBotFace = api;
})(typeof window !== "undefined" ? window : globalThis);
