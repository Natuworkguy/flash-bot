// The simulated robot in 3D, built to the StackChan's shape (in millimetres): a light grey cube of a head
// with a black glass front, the screen and its sensors; on its side a label, the USB-C port, a port and a
// button, with vents behind; under it the grey turret it turns on, and the dark base in two halves. Its 12
// RGB lights are curved light pipes over the head's two top edges, wrapping the corner from the top down
// the side, six a side running front to back. Drag to look around it; the top of its head is its touch
// panel, and its screen can be touched. Needs three.js (window.FlashThree), which Flash ships.
(function (root) {
  "use strict";
  const T = root.FlashThree;
  if (!T) { root.Sim3D = null; return; }
  const THREE = T.THREE;
  const W = 54, H = 54, D = 56, R = 6.5, BEVEL = 1.6;   // the head; R and BEVEL make its rounded edges
  const deg = (v) => (v * Math.PI) / 180;

  function roundedRect(w, h, r) {
    const s = new THREE.Shape(), x = -w / 2, y = -h / 2;
    s.moveTo(x + r, y);
    s.lineTo(x + w - r, y); s.absarc(x + w - r, y + r, r, -Math.PI / 2, 0, false);
    s.lineTo(x + w, y + h - r); s.absarc(x + w - r, y + h - r, r, 0, Math.PI / 2, false);
    s.lineTo(x + r, y + h); s.absarc(x + r, y + h - r, r, Math.PI / 2, Math.PI, false);
    s.lineTo(x, y + r); s.absarc(x + r, y + r, r, Math.PI, Math.PI * 1.5, false);
    return s;
  }
  // A rounded slab W x H, DEPTH thick, its front face at z = 0, standing in the x-y plane.
  function slab(w, h, r, depth, bevel = 0) {
    const g = new THREE.ExtrudeGeometry(roundedRect(w - bevel * 2, h - bevel * 2, Math.max(0.2, r - bevel)), {
      depth: Math.max(0.01, depth - bevel * 2), bevelEnabled: bevel > 0, bevelThickness: bevel, bevelSize: bevel,
      bevelSegments: 4, curveSegments: 20 });
    g.translate(0, 0, -depth + bevel);
    return g;
  }
  // A strip of a cylinder's surface: round (CX, CY) at RADIUS, from angle A0 to A1, along z from Z0 to Z1.
  function arcStrip(cx, cy, radius, a0, a1, z0, z1, steps = 14) {
    const pos = [], nor = [], uv = [], idx = [];
    for (let i = 0; i <= steps; i++) {
      const a = a0 + ((a1 - a0) * i) / steps, c = Math.cos(a), s = Math.sin(a);
      for (const [j, z] of [[0, z0], [1, z1]]) {
        pos.push(cx + radius * c, cy + radius * s, z); nor.push(c, s, 0); uv.push(i / steps, j);
      }
    }
    for (let i = 0; i < steps; i++) { const k = i * 2; idx.push(k, k + 2, k + 1, k + 1, k + 2, k + 3); }
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(pos, 3));
    g.setAttribute("normal", new THREE.Float32BufferAttribute(nor, 3));
    g.setAttribute("uv", new THREE.Float32BufferAttribute(uv, 2));
    g.setIndex(idx);
    return g;
  }
  function textTexture(text, w, h, draw) {
    const c = document.createElement("canvas"); c.width = w; c.height = h;
    draw(c.getContext("2d"), w, h, text);
    const t = new THREE.CanvasTexture(c); t.colorSpace = THREE.SRGBColorSpace; t.anisotropy = 4;
    return t;
  }
  // Fine grain for moulded plastic (and coarser for the bead-blasted base): bump and roughness both.
  function grainTexture(size, coarse) {
    const c = document.createElement("canvas"); c.width = c.height = size;
    const x = c.getContext("2d"), img = x.createImageData(size, size);
    let seed = coarse ? 7 : 3;
    const rnd = () => ((seed = (seed * 16807) % 2147483647) / 2147483647);
    for (let i = 0; i < size * size; i++) {
      const v = 128 + (rnd() - 0.5) * (coarse ? 120 : 60) + (rnd() - 0.5) * 20;
      img.data[i * 4] = img.data[i * 4 + 1] = img.data[i * 4 + 2] = v; img.data[i * 4 + 3] = 255;
    }
    x.putImageData(img, 0, 0);
    if (!coarse) { x.globalAlpha = 0.5; x.filter = "blur(1px)"; x.drawImage(c, 0, 0); }
    const t = new THREE.CanvasTexture(c);
    t.wrapS = t.wrapT = THREE.RepeatWrapping;
    t.repeat.set(coarse ? 3 : 2, coarse ? 3 : 2);
    return t;
  }
  // A photo studio, for what its glass and plastic reflect: a dark room, a big softbox above and in front,
  // a strip light either side, a warm bounce off the desk.
  function studio(renderer) {
    const room = new THREE.Scene();
    const box = new THREE.Mesh(new THREE.BoxGeometry(100, 60, 100), new THREE.MeshBasicMaterial({ color: 0x18181a, side: THREE.BackSide }));
    box.position.y = 20;
    room.add(box);
    const panel = (w, h, k, colour, x, y, z, look) => {
      const m = new THREE.Mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial({ color: colour, side: THREE.DoubleSide }));
      m.material.color.multiplyScalar(k);
      m.position.set(x, y, z); m.lookAt(...look);
      room.add(m);
    };
    panel(40, 26, 5.5, 0xffffff, -8, 44, 18, [0, 0, 0]);       // the key, above and in front
    panel(8, 44, 3.2, 0xf3f6ff, -46, 16, -6, [0, 10, 0]);      // a strip on its left
    panel(8, 44, 2.4, 0xfff6ec, 46, 18, -14, [0, 10, 0]);      // and its right, behind
    panel(60, 14, 0.45, 0xf4f2ee, 0, -9, 28, [0, 10, 0]);      // light off the desk in front
    panel(30, 18, 0.9, 0xffffff, 10, 30, -46, [0, 0, 0]);      // a little from behind
    const pmrem = new THREE.PMREMGenerator(renderer);
    const env = pmrem.fromScene(room, 0.02).texture;
    pmrem.dispose();
    return env;
  }
  // A light pipe's LED: brightest where the LED sits, fading to its ends.
  function hotspotTexture() {
    return textTexture("", 128, 16, (x, w, h) => {
      const g = x.createLinearGradient(0, 0, w, 0);
      g.addColorStop(0, "#5a5a5a"); g.addColorStop(0.5, "#ffffff"); g.addColorStop(1, "#5a5a5a");
      x.fillStyle = g; x.fillRect(0, 0, w, h);
      const v = x.createLinearGradient(0, 0, 0, h);
      v.addColorStop(0, "rgba(0,0,0,.35)"); v.addColorStop(0.5, "rgba(0,0,0,0)"); v.addColorStop(1, "rgba(0,0,0,.35)");
      x.fillStyle = v; x.fillRect(0, 0, w, h);
    });
  }
  // The soft dark of where it stands on the desk.
  function contactTexture() {
    return textTexture("", 128, 128, (x, w) => {
      const g = x.createRadialGradient(w / 2, w / 2, w * 0.18, w / 2, w / 2, w / 2);
      g.addColorStop(0, "rgba(0,0,0,.55)"); g.addColorStop(0.55, "rgba(0,0,0,.18)"); g.addColorStop(1, "rgba(0,0,0,0)");
      x.fillStyle = g; x.fillRect(0, 0, w, w);
    });
  }
  // Light added to what is behind, never to the picture's own alpha: no dark ring on a light page.
  const glowBlend = { blending: THREE.CustomBlending, blendEquation: THREE.AddEquation, blendSrc: THREE.SrcAlphaFactor,
    blendDst: THREE.OneFactor, blendSrcAlpha: THREE.ZeroFactor, blendDstAlpha: THREE.OneFactor };
  function glowTexture() {
    return textTexture("", 64, 64, (x, w) => {
      const g = x.createRadialGradient(w / 2, w / 2, 0, w / 2, w / 2, w / 2);
      g.addColorStop(0, "rgba(255,255,255,1)"); g.addColorStop(0.35, "rgba(255,255,255,.45)"); g.addColorStop(1, "rgba(255,255,255,0)");
      x.fillStyle = g; x.fillRect(0, 0, w, w);
    });
  }

  function create(holder, faceCanvas, on) {
    const renderer = new THREE.WebGLRenderer({ antialias: true, alpha: true });
    renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
    renderer.outputColorSpace = THREE.SRGBColorSpace;
    renderer.toneMapping = THREE.NeutralToneMapping;
    renderer.toneMappingExposure = 1.05;
    renderer.shadowMap.enabled = true;
    renderer.shadowMap.type = THREE.VSMShadowMap;
    renderer.domElement.style.cssText = "display:block;width:100%;height:100%;touch-action:none";
    holder.appendChild(renderer.domElement);

    const scene = new THREE.Scene();
    scene.environment = studio(renderer);
    scene.environmentIntensity = 0.95;
    // The key light, as the softbox above: soft-edged shadows.
    const sun = new THREE.DirectionalLight(0xfffaf2, 1.35);
    sun.position.set(-70, 230, 120);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, { left: -80, right: 80, top: 80, bottom: -80, near: 60, far: 500 });
    sun.shadow.radius = 10;
    sun.shadow.blurSamples = 16;
    sun.shadow.bias = -0.0004;
    const rim = new THREE.DirectionalLight(0xdfe8ff, 0.55);
    rim.position.set(160, 90, -140);
    scene.add(sun, rim, new THREE.HemisphereLight(0xffffff, 0x3a3836, 0.18));
    const floor = new THREE.Mesh(new THREE.PlaneGeometry(600, 600), new THREE.ShadowMaterial({ opacity: 0.26 }));
    floor.rotation.x = -Math.PI / 2; floor.receiveShadow = true;
    scene.add(floor);
    const contact = new THREE.Mesh(new THREE.PlaneGeometry(112, 92), new THREE.MeshBasicMaterial({ map: contactTexture(), transparent: true, depthWrite: false }));
    contact.rotation.x = -Math.PI / 2; contact.position.y = 0.05;
    scene.add(contact);

    const fine = grainTexture(256, false), coarse = grainTexture(256, true);
    // Moulded plastic: a fine texture you see only where the light skims it, a faint sheen on top.
    const shell = new THREE.MeshPhysicalMaterial({ color: 0xdcdddf, roughness: 0.5, roughnessMap: fine, bumpMap: fine, bumpScale: 0.025,
      clearcoat: 0.18, clearcoatRoughness: 0.45, specularIntensity: 0.6 });
    const darkPlastic = new THREE.MeshPhysicalMaterial({ color: 0x141415, roughness: 0.55, bumpMap: fine, bumpScale: 0.02 });
    const hole = new THREE.MeshStandardMaterial({ color: 0x060606, roughness: 0.9 });
    const glass = new THREE.MeshPhysicalMaterial({ color: 0x030304, roughness: 0.035, metalness: 0, clearcoat: 1, clearcoatRoughness: 0.02,
      ior: 1.52, specularIntensity: 1, envMapIntensity: 1.3 });
    const turretGrey = new THREE.MeshPhysicalMaterial({ color: 0x9a9b9e, roughness: 0.62, roughnessMap: fine, bumpMap: fine, bumpScale: 0.02, specularIntensity: 0.5 });
    const baseGrey = new THREE.MeshPhysicalMaterial({ color: 0x3c3d41, roughness: 0.82, roughnessMap: coarse, bumpMap: coarse, bumpScale: 0.06 });
    const rubber = new THREE.MeshStandardMaterial({ color: 0x0d0d0d, roughness: 0.95 });
    const steel = new THREE.MeshPhysicalMaterial({ color: 0xc4c6ca, metalness: 1, roughness: 0.42, envMapIntensity: 1.4 });
    const add = (parent, geo, mat, x = 0, y = 0, z = 0) => {
      const m = new THREE.Mesh(geo, mat); m.position.set(x, y, z); m.castShadow = m.receiveShadow = true; parent.add(m); return m;
    };

    // --- The base: two dark halves, chamfered, split down the middle, a mounting hole at each outer corner ---
    const base = new THREE.Group();
    scene.add(base);
    for (const side of [-1, 1]) {
      const s = new THREE.Shape(), a = 36, b = 27, c = 9;   // half-width, half-depth, chamfer
      const x0 = side * 0.9, x1 = side * a;
      const pts = [[x0, -b], [x1 - side * c, -b], [x1, -b + c], [x1, b - c], [x1 - side * c, b], [x0, b]];
      s.moveTo(...pts[0]); for (const p of pts.slice(1)) s.lineTo(...p);
      const g = new THREE.ExtrudeGeometry(s, { depth: 7, bevelEnabled: true, bevelThickness: 1, bevelSize: 1, bevelSegments: 3 });
      g.rotateX(-Math.PI / 2);
      add(base, g, baseGrey, 0, 1, 0);
      for (const z of [-17, 17]) {
        // a counterbored hole with a screw in it, its head a little below the top
        add(base, new THREE.CylinderGeometry(2.7, 2.5, 1.2, 32), hole, side * 29, 8.7, z);
        add(base, new THREE.CylinderGeometry(2.1, 2.2, 0.8, 32), steel, side * 29, 8.6, z);
        for (const turn of [0, Math.PI / 2]) {
          const slot = add(base, new THREE.BoxGeometry(2.4, 0.3, 0.45), hole, side * 29, 9.02, z);
          slot.rotation.y = turn + Math.PI / 4;
        }
        // a rubber foot under each corner
        add(base, new THREE.CylinderGeometry(3.2, 3.4, 1, 24), rubber, side * 29, 0.5, z);
      }
    }
    // --- What turns on it: a wide grey disc and the turret ---
    const pan = new THREE.Group();
    pan.position.y = 9;
    base.add(pan);
    add(pan, new THREE.CylinderGeometry(22, 23, 3, 64), turretGrey, 0, 1.5, 0);
    add(pan, new THREE.TorusGeometry(22.4, 0.35, 8, 64), turretGrey, 0, 3, 0).rotation.x = Math.PI / 2;
    add(pan, new THREE.CylinderGeometry(16.5, 17.5, 11, 64), turretGrey, 0, 8.5, 0);
    // the seam round the turret, and the dark gap between it and the head
    add(pan, new THREE.CylinderGeometry(17.12, 17.12, 0.35, 64), hole, 0, 7.4, 0);
    add(pan, new THREE.CylinderGeometry(15.2, 15.2, 1.2, 64), hole, 0, 14.4, 0);
    // --- The head, tilting about its axle low inside it ---
    const tilt = new THREE.Group();
    tilt.position.set(0, 20, 0);
    pan.add(tilt);
    const head = new THREE.Group();
    head.position.y = H / 2 - 5;
    tilt.add(head);
    // The shell in two parts, as it's moulded: the body, and the front frame, a fine dark line between them.
    const FRONT = 4.2, LINE = 0.35;
    const shellMesh = add(head, slab(W, H, R + BEVEL, D - FRONT - LINE, BEVEL), shell, 0, 0, D / 2 - FRONT - LINE);
    add(head, slab(W - 1.1, H - 1.1, R + BEVEL - 0.5, LINE + 0.4), hole, 0, 0, D / 2 - FRONT + 0.2);
    const frame = add(head, slab(W, H, R + BEVEL, FRONT, BEVEL * 0.6), shell, 0, 0, D / 2);
    // the front: black glass set in the frame, the screen under it, the sensors
    add(head, slab(W - 3.6, H - 3.6, R - 0.8, 0.9, 0.25), glass, 0, 0, D / 2 + 0.55);
    const faceTex = new THREE.CanvasTexture(faceCanvas);
    faceTex.colorSpace = THREE.SRGBColorSpace;
    faceTex.anisotropy = 8;
    const screenMat = new THREE.MeshBasicMaterial({ map: faceTex, toneMapped: false });
    const screen = add(head, new THREE.PlaneGeometry(40.8, 30.6), screenMat, 0, 5.5, D / 2 + 0.6);
    screen.castShadow = screen.receiveShadow = false;
    // the glass over the screen: only what it reflects, added to the picture under it
    const cover = add(head, new THREE.PlaneGeometry(W - 4.2, H - 4.2), new THREE.MeshPhysicalMaterial({ color: 0x000000, roughness: 0.03,
      clearcoat: 1, clearcoatRoughness: 0.02, ior: 1.52, transparent: true, depthWrite: false, ...glowBlend, envMapIntensity: 0.75 }), 0, 0, D / 2 + 0.67);
    cover.castShadow = cover.receiveShadow = false;
    const sensorY = -15.5, front = D / 2 + 0.65;
    const ring = add(head, new THREE.TorusGeometry(2.1, 0.42, 12, 40), new THREE.MeshStandardMaterial({ color: 0xc08a5a, metalness: 0.7, roughness: 0.3 }), -3, sensorY, front);
    ring.castShadow = false;
    add(head, new THREE.CircleGeometry(1.75, 32), new THREE.MeshPhysicalMaterial({ color: 0x1b2730, roughness: 0.05, clearcoat: 1 }), -3, sensorY, front + 0.01);
    for (const x of [-17, 17]) add(head, new THREE.CircleGeometry(0.55, 16), new THREE.MeshBasicMaterial({ color: 0x050505 }), x, sensorY, front + 0.01);
    const irMat = new THREE.MeshStandardMaterial({ color: 0x4f6f78, roughness: 0.3, emissive: 0x000000 });
    for (const x of [5.5, 8.5]) add(head, new THREE.CircleGeometry(0.6, 16), irMat, x, sensorY, front + 0.01);
    // its side (its right): the button, USB-C, a port, the label, and vents behind
    const sideX = -W / 2 - 0.02, sideFront = D / 2 - 5;
    const onSide = (mesh) => { mesh.rotation.y = -Math.PI / 2; return mesh; };
    onSide(add(head, slab(4.6, 4.6, 1.4, 0.6, 0.2), new THREE.MeshStandardMaterial({ color: 0xc9cacc, roughness: 0.5 }), sideX - 0.3, 15, sideFront));
    onSide(add(head, slab(3.4, 9.2, 1.6, 0.4), darkPlastic, sideX - 0.1, 2, sideFront));
    onSide(add(head, slab(3.6, 6.4, 0.6, 0.5), new THREE.MeshStandardMaterial({ color: 0xc24a32, roughness: 0.5 }), sideX - 0.2, -11, sideFront));
    const label = textTexture("StackChan", 96, 384, (x, w, h, text) => {
      x.fillStyle = "#f4f4f2"; x.fillRect(0, 0, w, h);
      x.fillStyle = "#1a1a1a"; x.fillRect(0, h * 0.78, w, h * 0.22);
      x.save(); x.translate(w * 0.62, h * 0.06); x.rotate(Math.PI / 2);
      x.font = "600 46px Inter, system-ui, sans-serif"; x.fillStyle = "#1c1c1c"; x.fillText(text, 0, 0); x.restore();
    });
    onSide(add(head, new THREE.PlaneGeometry(8.5, 34), new THREE.MeshStandardMaterial({ map: label, roughness: 0.7 }), sideX - 0.05, 3, sideFront - 9));
    for (const [z, y] of [[-4, 15], [-10.5, 15], [-17, 15], [-23.5, 15]]) {
      // a slot through the shell: a dark inside, and a chamfered lip catching the light
      const v = add(head, new THREE.CylinderGeometry(2.6, 2.6, 2.2, 32), hole, sideX + 1, y, z);
      v.rotation.z = Math.PI / 2; v.scale.set(1.25, 1, 0.75);
      const lip = add(head, new THREE.TorusGeometry(2.6, 0.32, 10, 32), shell, sideX + 0.05, y, z);
      lip.rotation.y = Math.PI / 2; lip.scale.set(0.75, 1.25, 1);
    }
    // its two microphones, pinholes on top at the front
    for (const x of [-9, 9]) add(head, new THREE.CylinderGeometry(0.45, 0.45, 0.6, 16), hole, x, H / 2 - 0.05, D / 2 - 7);
    // the speaker grille under its chin
    for (let i = 0; i < 5; i++) for (let j = 0; j < 3; j++) {
      add(head, new THREE.CylinderGeometry(0.5, 0.5, 0.5, 12), hole, -6 + i * 3, -H / 2 + 0.05, D / 2 - 9 - j * 3);
    }

    // --- The lights: light pipes over each top edge, from the top down round the corner, six a side ---
    const glowTex = glowTexture(), hotTex = hotspotTexture();
    const leds = [];   // in the firmware's order: the left row front to back, then the right row back to front
    const rows = { left: [], right: [] };
    const zFront = D / 2 - 4, zBack = -D / 2 + 4, seg = (zFront - zBack) / 6, gap = 0.9;
    const outer = R + BEVEL + 0.35;
    for (const [side, cx, a0, a1] of [["left", -(W / 2 - R - BEVEL), Math.PI / 2, Math.PI], ["right", W / 2 - R - BEVEL, 0, Math.PI / 2]]) {
      for (let k = 0; k < 6; k++) {
        const z1 = zFront - k * seg, z0 = z1 - seg + gap;
        // frosted acrylic: milky, a soft sheen, its LED a bright spot in the middle when it's on
        const mat = new THREE.MeshPhysicalMaterial({ color: 0xf2f2ef, roughness: 0.34, clearcoat: 0.6, clearcoatRoughness: 0.25,
          emissive: 0x000000, emissiveMap: hotTex, transparent: true, opacity: 0.93, sheen: 0.4, sheenRoughness: 0.5, sheenColor: 0xffffff });
        const pipe = add(head, arcStrip(cx, H / 2 - R - BEVEL, outer, a0 - deg(4), a1 + deg(4), z0, z1), mat);
        pipe.castShadow = false;
        const mid = (a0 + a1) / 2;
        const glow = new THREE.Sprite(new THREE.SpriteMaterial({ map: glowTex, color: 0x000000, depthWrite: false, transparent: true, ...glowBlend }));
        glow.visible = false;
        glow.position.set(cx + Math.cos(mid) * (outer + 1.5), H / 2 - R - BEVEL + Math.sin(mid) * (outer + 1.5), (z0 + z1) / 2);
        glow.scale.setScalar(11);
        head.add(glow);
        rows[side].push({ mat, glow });
      }
    }
    // left row front (k=0) to back, then right row back (k=5) to front
    for (let k = 0; k < 6; k++) leds.push(rows.left[k]);
    for (let k = 5; k >= 0; k--) leds.push(rows.right[k]);
    const spill = [-1, 1].map((s) => {
      const l = new THREE.PointLight(0x000000, 0, 140, 1.6);
      l.position.set(s * (W / 2 + 4), H / 2 + 4, 0);
      head.add(l);
      return l;
    });

    // An NFC card, brought down onto the top of its head and away.
    const card = new THREE.Mesh(slab(54, 85.6, 3.2, 0.8), new THREE.MeshStandardMaterial({ color: 0xf1ede4, roughness: 0.45 }));
    card.rotation.x = -Math.PI / 2;
    card.visible = false;
    card.castShadow = true;
    head.add(card);
    let cardAt = -1;

    // --- The view: a three-quarter look from its right, as in a product photo; drag to look around ---
    const camera = new THREE.PerspectiveCamera(30, 1, 5, 2000);
    const controls = new T.OrbitControls(camera, renderer.domElement);
    controls.enableDamping = true; controls.dampingFactor = 0.08; controls.enablePan = false;
    controls.minDistance = 120; controls.maxDistance = 520;
    controls.minPolarAngle = deg(15); controls.maxPolarAngle = deg(88);
    function home() {
      controls.target.set(0, 42, 0);
      camera.position.set(-134, 104, 206);
      controls.update();
    }
    home();
    renderer.domElement.addEventListener("dblclick", home);

    // --- Touching it: the top of its head is its touch panel; its screen can be touched too ---
    const ray = new THREE.Raycaster(), pointer = new THREE.Vector2();
    const hit = (e) => {
      const r = renderer.domElement.getBoundingClientRect();
      pointer.set(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1);
      ray.setFromCamera(pointer, camera);
      const found = ray.intersectObjects([screen, shellMesh, frame], false)[0];
      if (!found) return null;
      const local = head.worldToLocal(found.point.clone());
      if (found.object === screen) return { what: "screen", x: found.uv.x * faceCanvas.width, y: (1 - found.uv.y) * faceCanvas.height };
      return local.y > H / 2 - 3 ? { what: "top", z: local.z } : null;
    };
    let touch = null, holdTimer = 0;
    renderer.domElement.addEventListener("pointerdown", (e) => {
      const h = hit(e);
      if (!h) return;
      if (h.what === "screen") { on.screen && on.screen(h.x, h.y); return; }
      controls.enabled = false;
      touch = { z: h.z, at: performance.now(), done: false };
      holdTimer = setTimeout(() => { if (touch && !touch.done) { touch.done = true; on.touch("hold"); } }, 1200);
    });
    renderer.domElement.addEventListener("pointermove", (e) => {
      if (!touch || touch.done) return;
      const h = hit(e);
      if (!h || h.what !== "top") return;
      const dz = h.z - touch.z;   // its front is +z: a stroke from the front to the back goes toward -z
      if (Math.abs(dz) > 14) { touch.done = true; clearTimeout(holdTimer); on.touch(dz < 0 ? "forward" : "back"); }
    });
    const up = () => {
      if (!touch) return;
      clearTimeout(holdTimer);
      if (!touch.done && performance.now() - touch.at < 600) on.touch("tap");
      touch = null;
      controls.enabled = true;
    };
    renderer.domElement.addEventListener("pointerup", up);
    renderer.domElement.addEventListener("pointercancel", up);
    renderer.domElement.addEventListener("pointermove", (e) => {
      if (touch) return;
      const h = hit(e);
      renderer.domElement.style.cursor = h ? (h.what === "top" ? "grab" : "pointer") : "";
    });

    let irUntil = 0;
    function resize() {
      const w = Math.max(1, holder.clientWidth), h = Math.max(1, holder.clientHeight);
      renderer.setSize(w, h, false);
      camera.aspect = w / h; camera.updateProjectionMatrix();
    }
    new ResizeObserver(resize).observe(holder);
    resize();

    // Each frame: where its servos are, its lights' colours (12 of [r, g, b], 0..255), its screen.
    function update(state) {
      pan.rotation.y = deg(state.yaw || 0);
      tilt.rotation.x = -deg(state.pitch || 0);
      faceTex.needsUpdate = true;
      screenMat.color.setScalar(state.dark ? 0 : 1);
      const sums = [[0, 0, 0], [0, 0, 0]];
      (state.leds || []).forEach(([r, g, b], i) => {
        const L = leds[i], peak = Math.max(r, g, b), lit = peak / 255;
        if (!L) return;
        const lift = peak > 0 ? 255 / peak : 0;
        L.mat.emissive.setRGB((r * lift) / 255, (g * lift) / 255, (b * lift) / 255);
        L.mat.emissiveIntensity = peak > 1 ? 0.5 + 3.2 * lit : 0;
        // off, no glow at all (not a black one)
        L.glow.visible = peak > 1;
        L.glow.material.color.setRGB(r / 255, g / 255, b / 255).multiplyScalar(0.8);
        const side = sums[i < 6 ? 0 : 1]; side[0] += r; side[1] += g; side[2] += b;
      });
      sums.forEach((sum, k) => {
        const peak = Math.max(...sum) / 6;
        spill[k].color.setRGB(sum[0] / 6 / 255, sum[1] / 6 / 255, sum[2] / 6 / 255).multiplyScalar(peak > 0 ? 255 / peak : 0);
        spill[k].intensity = (peak / 255) * 900;
      });
      irMat.emissive.setHex(performance.now() < irUntil ? 0x9a6cff : 0x000000);
      if (cardAt >= 0) {
        const e = (performance.now() - cardAt) / 1000, k = e < 0.35 ? e / 0.35 : e < 0.8 ? 1 : Math.max(0, 1 - (e - 0.8) / 0.4);
        const ease = k * k * (3 - 2 * k);
        card.visible = e < 1.25;
        card.position.set(0, H / 2 + 2 + (1 - ease) * 60, 4 + (1 - ease) * 20);
        card.rotation.z = (1 - ease) * 0.25;
        if (!card.visible) cardAt = -1;
      }
      controls.update();
      renderer.render(scene, camera);
    }
    return {
      update,
      cardTap() { cardAt = performance.now(); },
      ir(ms = 450) { irUntil = performance.now() + ms; },
      home,
    };
  }

  // Whether this browser can draw it (WebGL).
  function supported() {
    try { const c = document.createElement("canvas"); return !!(c.getContext("webgl2") || c.getContext("webgl")); } catch (_) { return false; }
  }
  root.Sim3D = { create, supported };
})(typeof window !== "undefined" ? window : globalThis);
