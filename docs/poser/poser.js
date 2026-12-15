// Alice pose editor. Everything here is in three.js; the numbers it exports are applied to the game's skinned mesh by
// tools/bake_alice.py (apply_pose), and tools/check_pose_parity.py proves both give the same vertices.
import * as THREE from 'three';
import { OrbitControls } from './vendor/OrbitControls.js';
import { TransformControls } from './vendor/TransformControls.js';

const $ = (id) => document.getElementById(id);
const say = (t) => { $('status').textContent = t; clearTimeout(say.t); say.t = setTimeout(() => ($('status').textContent = ''), 3000); };

const [alice, bike] = await Promise.all([fetch('alice.json').then((r) => r.json()), fetch('bike.json').then((r) => r.json())]);

// ---------------------------------------------------------------------------------------------------- scene
const canvas = $('view');
const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, preserveDrawingBuffer: true });
renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
const scene = new THREE.Scene();
scene.background = new THREE.Color(0x14161b);
const camera = new THREE.PerspectiveCamera(38, 1, 0.05, 100);
const orbit = new OrbitControls(camera, canvas);
orbit.target.set(0, 0.75, 0);
orbit.enableDamping = true;
orbit.dampingFactor = 0.12;

const amb = new THREE.AmbientLight(0xffffff, 1.15);
const sun = new THREE.DirectionalLight(0xffffff, 1.6);
sun.position.set(-2, 4, 3);
scene.add(amb, sun);
const grid = new THREE.GridHelper(8, 32, 0x3a4150, 0x252a33);
scene.add(grid);
const axes = new THREE.AxesHelper(0.4);
axes.position.set(0, 0.002, 0);
scene.add(axes);

function resize() {
  const r = $('stage').getBoundingClientRect();
  renderer.setSize(r.width, r.height, false);
  camera.aspect = r.width / r.height;
  camera.updateProjectionMatrix();
}
new ResizeObserver(resize).observe($('stage'));
resize();

function setView(name) {
  const t = new THREE.Vector3(0, 0.75, 0), d = 3.4;
  const dirs = { right: [-1, 0.08, 0], left: [1, 0.08, 0], front: [0, 0.1, 1], back: [0, 0.1, -1], top: [0, 1, 0.001], q: [-0.75, 0.38, 0.75] };
  const v = new THREE.Vector3(...dirs[name]).normalize().multiplyScalar(d);
  camera.position.copy(t).add(v);
  orbit.target.copy(t);
  orbit.update();
}
setView('q');
document.querySelectorAll('#views button').forEach((b) => (b.onclick = () => setView(b.dataset.v)));

// ---------------------------------------------------------------------------------------------------- textures
const texLoader = new THREE.TextureLoader();
function tex(url) {
  const t = texLoader.load(url);
  t.flipY = false;                       // uv v runs down the image, as in the files the game was baked from
  t.colorSpace = THREE.SRGBColorSpace;
  t.magFilter = THREE.NearestFilter;     // the DS samples nearest
  t.minFilter = THREE.NearestFilter;
  return t;
}
const allMats = [];
function mat(map) {
  const m = new THREE.MeshLambertMaterial({ map });
  m.userData.map = map;
  allMats.push(m);
  return m;
}

// ---------------------------------------------------------------------------------------------------- the bike
// The game draws the bike with glRotateYi(8192): its model-space nose (-X) points along +Z. This viewer's +Z is forward.
const bikeGroup = new THREE.Group();
bikeGroup.rotation.y = Math.PI / 2;
{
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.Float32BufferAttribute(bike.pos, 3));
  g.setAttribute('uv', new THREE.Float32BufferAttribute(bike.uv, 2));
  g.setIndex(bike.tri);
  g.computeVertexNormals();
  const m = mat(tex(bike.tex));
  bikeGroup.add(new THREE.Mesh(g, m));
  bikeGroup.userData.mat = m;
}
scene.add(bikeGroup);

// ---------------------------------------------------------------------------------------------------- Alice
const aliceRoot = new THREE.Group();          // placed on the bike; scaled to game units
const rig = new THREE.Group();                // the file's frame (metres), shifted so the hips sit over the origin like the baked frames
aliceRoot.scale.setScalar(alice.scale);
rig.position.set(-alice.cx[0], -alice.cx[1], -alice.cx[2]);
aliceRoot.add(rig);
scene.add(aliceRoot);

const N = alice.bones.length;
const names = alice.bones.map((b) => b.n);
const idxOf = Object.fromEntries(names.map((n, i) => [n, i]));
const bones = alice.bones.map((b) => {
  const o = new THREE.Bone();
  o.name = b.n;
  o.position.set(...b.t);
  o.quaternion.set(...b.q);
  return o;
});
alice.bones.forEach((b, i) => (b.p < 0 ? rig : bones[b.p]).add(bones[i]));
const bindLocalQ = alice.bones.map((b) => new THREE.Quaternion(...b.q));
const bindLocalT = alice.bones.map((b) => new THREE.Vector3(...b.t));
const bindRigQ = alice.bones.map((b) => new THREE.Quaternion(...b.wq));
const bindRigP = alice.bones.map((b) => new THREE.Vector3(...b.wt));
const parentOf = alice.bones.map((b) => b.p);

aliceRoot.updateMatrixWorld(true);
const skeleton = new THREE.Skeleton(bones);
const aliceMeshes = alice.parts.map((p) => {
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.Float32BufferAttribute(p.pos, 3));
  g.setAttribute('uv', new THREE.Float32BufferAttribute(p.uv, 2));
  g.setAttribute('skinIndex', new THREE.Uint16BufferAttribute(p.joints, 4));
  g.setAttribute('skinWeight', new THREE.Float32BufferAttribute(p.weights, 4));
  g.computeVertexNormals();
  const m = mat(tex(p.tex));
  const mesh = new THREE.SkinnedMesh(g, m);
  mesh.frustumCulled = false;
  rig.add(mesh);
  return mesh;
});
rig.updateMatrixWorld(true);
aliceMeshes.forEach((m) => m.bind(skeleton));

// ---------------------------------------------------------------------------------------------------- forward kinematics in the rig's (metre) frame
function fk() {
  const q = new Array(N), p = new Array(N);
  for (let i = 0; i < N; i++) {
    const pi = parentOf[i];
    if (pi < 0) { q[i] = bones[i].quaternion.clone(); p[i] = bones[i].position.clone(); }
    else {
      q[i] = q[pi].clone().multiply(bones[i].quaternion);
      p[i] = p[pi].clone().add(bones[i].position.clone().applyQuaternion(q[pi]));
    }
  }
  return { q, p };
}
function rigQuat(i) { return fk().q[i]; }
function setRigQuat(i, Q) {                    // set bone i's rig-space rotation (its parents stay as they are)
  const pi = parentOf[i];
  const pq = pi < 0 ? new THREE.Quaternion() : rigQuat(pi);
  bones[i].quaternion.copy(pq.invert().multiply(Q)).normalize();
}
const mirrorQ = (q) => new THREE.Quaternion(q.x, -q.y, -q.z, q.w);
const partner = (n) => (n.startsWith('Left') ? 'Right' + n.slice(4) : n.startsWith('Right') ? 'Left' + n.slice(5) : null);
const sideOf = (n) => (n.startsWith('Left') ? 'L' : n.startsWith('Right') ? 'R' : 'C');

function mirrorPass(fromSide) {
  for (let i = 0; i < N; i++) {                // parents come first, so a partner's parent is already mirrored
    if (sideOf(names[i]) !== fromSide) continue;
    const pn = partner(names[i]);
    if (!pn) continue;
    const j = idxOf[pn];
    const D = rigQuat(i).multiply(bindRigQ[i].clone().invert());          // world rotation away from the bind pose
    setRigQuat(j, mirrorQ(D).multiply(bindRigQ[j]));
  }
}

// ---------------------------------------------------------------------------------------------------- pose in / out
const RIDER_DEFAULT = [0, 0.30, -0.12];
let rider = RIDER_DEFAULT.slice();
const EPS = 1e-5;

function getPose(name = 'ride') {
  const rot = {};
  for (let i = 0; i < N; i++) {
    const d = bindLocalQ[i].clone().invert().multiply(bones[i].quaternion);
    if (d.w < 0) { d.x = -d.x; d.y = -d.y; d.z = -d.z; d.w = -d.w; }
    if (Math.abs(d.x) + Math.abs(d.y) + Math.abs(d.z) > EPS) rot[names[i]] = [d.x, d.y, d.z, d.w].map((v) => +v.toFixed(6));
  }
  const h = bones[0].position.clone().sub(bindLocalT[0]);
  return { format: 'alice-pose', version: 1, name, hips: [h.x, h.y, h.z].map((v) => +v.toFixed(6)), rot, rider: rider.map((v) => +v.toFixed(4)) };
}
function setPose(p) {
  for (let i = 0; i < N; i++) { bones[i].quaternion.copy(bindLocalQ[i]); bones[i].position.copy(bindLocalT[i]); }
  if (p.hips) bones[0].position.add(new THREE.Vector3(...p.hips));
  for (const [n, q] of Object.entries(p.rot || {})) {
    const i = idxOf[n];
    if (i === undefined) continue;
    bones[i].quaternion.copy(bindLocalQ[i]).multiply(new THREE.Quaternion(...q)).normalize();
  }
  rider = (p.rider || RIDER_DEFAULT).slice();
  applyRider();
  refreshUI();
}
function applyRider() { aliceRoot.position.set(...rider); buildRiderUI.sync && buildRiderUI.sync(); }

// ---------------------------------------------------------------------------------------------------- history
const undoStack = [], redoStack = [];
let lastCommitted = JSON.stringify(getPose());
const KEY = 'alice-pose-ride-v1';
function commit() {
  const s = JSON.stringify(getPose());
  if (s === lastCommitted) return;
  undoStack.push(lastCommitted);
  if (undoStack.length > 200) undoStack.shift();
  redoStack.length = 0;
  lastCommitted = s;
  try { localStorage.setItem(KEY, s); } catch (e) {}
  $('json').value = JSON.stringify(JSON.parse(s), null, 1).replace(/\n\s+/g, ' ').replace(/ \}/g, '\n}');
}
function undo() { if (!undoStack.length) return; redoStack.push(lastCommitted); lastCommitted = undoStack.pop(); setPose(JSON.parse(lastCommitted)); }
function redo() { if (!redoStack.length) return; undoStack.push(lastCommitted); lastCommitted = redoStack.pop(); setPose(JSON.parse(lastCommitted)); }

// ---------------------------------------------------------------------------------------------------- markers, lines, handles
const markers = [];
const markerGroup = new THREE.Group();
bones.forEach((b, i) => {
  const s = sideOf(names[i]);
  const col = s === 'L' ? 0xff7a59 : s === 'R' ? 0x59a8ff : 0xffe066;
  const m = new THREE.Mesh(new THREE.SphereGeometry(0.016, 12, 8), new THREE.MeshBasicMaterial({ color: col, depthTest: false, transparent: true }));
  m.renderOrder = 20;
  m.userData = { bone: i, col };
  b.add(m);
  markers.push(m);
});
const lineGeo = new THREE.BufferGeometry();
lineGeo.setAttribute('position', new THREE.BufferAttribute(new Float32Array(N * 6), 3));
const lines = new THREE.LineSegments(lineGeo, new THREE.LineBasicMaterial({ color: 0xcfd6e4, depthTest: false, transparent: true, opacity: 0.8 }));
lines.renderOrder = 19;
lines.frustumCulled = false;
scene.add(lines);

const IK = {
  handL: { label: 'Left hand', chain: ['LeftArm', 'LeftForeArm', 'LeftHand'], pole: [0.5, 0, -1], col: 0x5cc8ff },
  handR: { label: 'Right hand', chain: ['RightArm', 'RightForeArm', 'RightHand'], pole: [-0.5, 0, -1], col: 0x5cc8ff },
  footL: { label: 'Left foot', chain: ['LeftUpLeg', 'LeftLeg', 'LeftFoot'], pole: [0, 0, 1], col: 0x5cc8ff },
  footR: { label: 'Right foot', chain: ['RightUpLeg', 'RightLeg', 'RightFoot'], pole: [0, 0, 1], col: 0x5cc8ff },
};
for (const [k, v] of Object.entries(IK)) {
  v.ids = v.chain.map((n) => idxOf[n]);
  v.pole = new THREE.Vector3(...v.pole).normalize();
  v.mesh = new THREE.Mesh(new THREE.BoxGeometry(0.05, 0.05, 0.05), new THREE.MeshBasicMaterial({ color: v.col, depthTest: false, transparent: true, opacity: 0.9 }));
  v.mesh.renderOrder = 21;
  v.mesh.userData = { ik: k };
  scene.add(v.mesh);
}

// ---------------------------------------------------------------------------------------------------- IK (two bones, swing only)
const fromTo = (a, b) => new THREE.Quaternion().setFromUnitVectors(a.clone().normalize(), b.clone().normalize());
let endKeep = null;                               // the hand / foot's rig-space rotation to hold while a target is dragged
function solveIK(k, Tworld) {
  const ch = IK[k];
  const [ia, ib, ic] = ch.ids;
  const T = rig.worldToLocal(Tworld.clone());
  let f = fk();
  const A = f.p[ia].clone(), B = f.p[ib].clone(), C = f.p[ic].clone();
  const L1 = B.distanceTo(A), L2 = C.distanceTo(B);
  const toT = T.clone().sub(A);
  const d = toT.length();
  if (d < 1e-6) return;
  const u = toT.clone().divideScalar(d);
  const dc = THREE.MathUtils.clamp(d, Math.abs(L1 - L2) + 1e-4, L1 + L2 - 1e-4);
  let p = B.clone().sub(A);
  p.addScaledVector(u, -p.dot(u));
  if (p.length() < 0.03 * L1) p = ch.pole.clone().addScaledVector(u, -ch.pole.dot(u));   // a straight limb has no bend yet: use the hint
  p.normalize();
  const a = (L1 * L1 - L2 * L2 + dc * dc) / (2 * dc), h = Math.sqrt(Math.max(L1 * L1 - a * a, 0));
  const B2 = A.clone().addScaledVector(u, a).addScaledVector(p, h);
  const C2 = A.clone().addScaledVector(u, dc);
  setRigQuat(ia, fromTo(B.clone().sub(A), B2.clone().sub(A)).multiply(f.q[ia]));
  f = fk();
  setRigQuat(ib, fromTo(f.p[ic].clone().sub(f.p[ib]), C2.clone().sub(f.p[ib])).multiply(f.q[ib]));
  if (endKeep && $('keepEnd').checked) setRigQuat(ic, endKeep);
}

// ---------------------------------------------------------------------------------------------------- selection and gizmo
const tc = new TransformControls(camera, canvas);
tc.setSize(0.8);
scene.add(tc);
let sel = null;                                   // { kind: 'bone', i } | { kind: 'ik', k }
let mode = 'rotate';
let dragging = false;

function select(s) {
  sel = s;
  if (!s) { tc.detach(); }
  else if (s.kind === 'bone') {
    tc.attach(bones[s.i]);
    const m = mode === 'move' && s.i === 0 ? 'translate' : 'rotate';
    tc.setMode(m);
    tc.setSpace(m === 'rotate' ? 'local' : 'world');
  } else {
    tc.attach(IK[s.k].mesh);
    tc.setMode('translate');
    tc.setSpace('world');
  }
  refreshUI();
}
function setMode(m) {
  mode = m;
  $('mRot').classList.toggle('on', m === 'rotate');
  $('mMove').classList.toggle('on', m === 'move');
  if (sel) select(sel);
  if (m === 'move' && !(sel && ((sel.kind === 'bone' && sel.i === 0) || sel.kind === 'ik'))) say('Move works on the hips and on the blue targets');
}
tc.addEventListener('dragging-changed', (e) => {
  dragging = e.value;
  orbit.enabled = !e.value;
  if (e.value) {
    if (sel && sel.kind === 'ik') endKeep = rigQuat(IK[sel.k].ids[2]);
  } else {
    endKeep = null;
    commit();
  }
});
tc.addEventListener('objectChange', () => {
  if (!sel) return;
  if (sel.kind === 'ik') {
    solveIK(sel.k, IK[sel.k].mesh.position);
    if ($('mirror').classList.contains('on')) mirrorPass(sideOf(IK[sel.k].chain[0]));
  } else if ($('mirror').classList.contains('on') && sideOf(names[sel.i]) !== 'C') {
    mirrorPass(sideOf(names[sel.i]));
  }
  refreshSliders();
});

// picking
const ray = new THREE.Raycaster();
ray.params.Line = { threshold: 0.01 };
let down = null;
canvas.addEventListener('pointerdown', (e) => { down = { x: e.clientX, y: e.clientY, axis: tc.axis }; });
canvas.addEventListener('pointerup', (e) => {
  if (!down || down.axis || tc.axis) { down = null; return; }
  if (Math.hypot(e.clientX - down.x, e.clientY - down.y) > 4) { down = null; return; }
  down = null;
  const r = canvas.getBoundingClientRect();
  const ndc = new THREE.Vector2(((e.clientX - r.left) / r.width) * 2 - 1, -((e.clientY - r.top) / r.height) * 2 + 1);
  ray.setFromCamera(ndc, camera);
  const targets = [...Object.values(IK).map((v) => v.mesh), ...(markersVisible() ? markers : [])];
  const hit = ray.intersectObjects(targets, false)[0];
  if (hit) {
    const ud = hit.object.userData;
    select(ud.ik ? { kind: 'ik', k: ud.ik } : { kind: 'bone', i: ud.bone });
  }
});
const markersVisible = () => $('showBones').checked;

// ---------------------------------------------------------------------------------------------------- the panels
const depth = (i) => { let d = 0; for (let p = parentOf[i]; p >= 0; p = parentOf[p]) d++; return d; };
function buildTree() {
  const t = $('tree');
  t.innerHTML = '';
  names.forEach((n, i) => {
    if (n === 'HeadTop_End' || n === 'headfront') return;
    const d = document.createElement('div');
    d.className = 'bone';
    d.style.paddingLeft = 6 + depth(i) * 9 + 'px';
    d.dataset.i = i;
    d.innerHTML = '<span class="dot"></span>' + n;
    d.onclick = () => select({ kind: 'bone', i });
    t.appendChild(d);
  });
  const k = $('iktree');
  k.innerHTML = '';
  for (const [key, v] of Object.entries(IK)) {
    const d = document.createElement('div');
    d.className = 'bone ik';
    d.dataset.k = key;
    d.innerHTML = '<span class="dot"></span>' + v.label;
    d.onclick = () => select({ kind: 'ik', k: key });
    k.appendChild(d);
  }
}
buildTree();

const AX = ['x', 'y', 'z'];
function buildSliders() {
  const s = $('sliders');
  s.innerHTML = '';
  AX.forEach((a, n) => {
    const r = document.createElement('div');
    r.className = 'row';
    r.innerHTML = `<span>${a.toUpperCase()}</span><input type="range" min="-180" max="180" step="0.5" value="0" data-a="${n}"><input type="number" min="-180" max="180" step="0.5" value="0" data-a="${n}">`;
    s.appendChild(r);
  });
  s.querySelectorAll('input').forEach((el) => {
    el.oninput = () => {
      if (!sel || sel.kind !== 'bone') return;
      const e = new THREE.Euler(...[0, 1, 2].map((n) => THREE.MathUtils.degToRad(+s.querySelector(`input[type=range][data-a="${n}"]`).value)), 'XYZ');
      if (el.type === 'number') { const rg = s.querySelector(`input[type=range][data-a="${el.dataset.a}"]`); rg.value = el.value; e[AX[el.dataset.a]] = THREE.MathUtils.degToRad(+el.value); }
      bones[sel.i].quaternion.copy(bindLocalQ[sel.i]).multiply(new THREE.Quaternion().setFromEuler(e)).normalize();
      if ($('mirror').classList.contains('on') && sideOf(names[sel.i]) !== 'C') mirrorPass(sideOf(names[sel.i]));
      s.querySelectorAll('input[type=number]').forEach((nn) => (nn.value = s.querySelector(`input[type=range][data-a="${nn.dataset.a}"]`).value));
    };
    el.onchange = commit;
  });
}
buildSliders();
function refreshSliders() {
  const s = $('sliders');
  if (!sel || sel.kind !== 'bone') { s.style.opacity = 0.35; return; }
  s.style.opacity = 1;
  const d = bindLocalQ[sel.i].clone().invert().multiply(bones[sel.i].quaternion);
  const e = new THREE.Euler().setFromQuaternion(d, 'XYZ');
  [e.x, e.y, e.z].forEach((v, n) => {
    const deg = THREE.MathUtils.radToDeg(v);
    s.querySelector(`input[type=range][data-a="${n}"]`).value = deg.toFixed(1);
    s.querySelector(`input[type=number][data-a="${n}"]`).value = deg.toFixed(1);
  });
}
function refreshUI() {
  document.querySelectorAll('#tree .bone').forEach((d) => {
    const i = +d.dataset.i;
    d.classList.toggle('sel', !!sel && sel.kind === 'bone' && sel.i === i);
    const q = bindLocalQ[i].clone().invert().multiply(bones[i].quaternion);
    const mod = Math.abs(q.x) + Math.abs(q.y) + Math.abs(q.z) > 1e-4 || (i === 0 && bones[0].position.distanceTo(bindLocalT[0]) > 1e-4);
    d.querySelector('.dot').classList.toggle('mod', mod);
  });
  document.querySelectorAll('#iktree .bone').forEach((d) => d.classList.toggle('sel', !!sel && sel.kind === 'ik' && sel.k === d.dataset.k));
  $('selname').textContent = !sel ? '—' : sel.kind === 'bone' ? names[sel.i] : IK[sel.k].label + ' target';
  markers.forEach((m, i) => m.material.color.setHex(sel && sel.kind === 'bone' && sel.i === i ? 0xffffff : m.userData.col));
  refreshSliders();
}

// rider offset
function buildRiderUI() {
  const box = $('rider');
  box.innerHTML = '';
  ['x', 'y', 'z'].forEach((a, n) => {
    const r = document.createElement('div');
    r.className = 'row';
    const lim = a === 'y' ? [-0.2, 0.9] : [-0.8, 0.8];
    r.innerHTML = `<span>${a.toUpperCase()}</span><input type="range" min="${lim[0]}" max="${lim[1]}" step="0.005" data-n="${n}"><input type="number" min="${lim[0]}" max="${lim[1]}" step="0.005" data-n="${n}">`;
    box.appendChild(r);
  });
  box.querySelectorAll('input').forEach((el) => {
    el.oninput = () => { rider[+el.dataset.n] = +el.value; applyRider(); };
    el.onchange = commit;
  });
  buildRiderUI.sync = () => box.querySelectorAll('input').forEach((el) => (el.value = rider[+el.dataset.n]));
  buildRiderUI.sync();
}
buildRiderUI();

// ---------------------------------------------------------------------------------------------------- buttons
$('mRot').onclick = () => setMode('rotate');
$('mMove').onclick = () => setMode('move');
$('mirror').onclick = () => $('mirror').classList.toggle('on');
$('undo').onclick = undo;
$('redo').onclick = redo;
$('reset').onclick = () => { setPose({}); commit(); say('reset to the A-pose'); };
$('resetBone').onclick = () => {
  if (!sel || sel.kind !== 'bone') return;
  bones[sel.i].quaternion.copy(bindLocalQ[sel.i]);
  if (sel.i === 0) bones[0].position.copy(bindLocalT[0]);
  if ($('mirror').classList.contains('on') && sideOf(names[sel.i]) !== 'C') mirrorPass(sideOf(names[sel.i]));
  refreshUI(); commit();
};
$('copyLR').onclick = () => {
  if (!sel || sel.kind !== 'bone' || sideOf(names[sel.i]) === 'C') { say('select a left or right bone first'); return; }
  mirrorPass(sideOf(names[sel.i])); refreshUI(); commit(); say('copied to the other side');
};
function download() {
  const blob = new Blob([JSON.stringify(getPose(), null, 1)], { type: 'application/json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = 'pose.json';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  say('pose.json downloaded');
}
$('download').onclick = download;
$('copy').onclick = async () => { try { await navigator.clipboard.writeText(JSON.stringify(getPose())); say('copied'); } catch (e) { $('json').select(); say('select-all and copy by hand'); } };
$('load').onclick = () => $('file').click();
$('file').onchange = async (e) => { const f = e.target.files[0]; if (!f) return; setPose(JSON.parse(await f.text())); commit(); say('loaded ' + f.name); };
$('paste').onclick = () => { try { setPose(JSON.parse($('json').value)); commit(); say('applied'); } catch (e) { say('not valid JSON'); } };

// view toggles
$('showBike').onchange = (e) => (bikeGroup.visible = e.target.checked);
$('showBones').onchange = (e) => { markers.forEach((m) => (m.visible = e.target.checked)); lines.visible = e.target.checked; Object.values(IK).forEach((v) => (v.mesh.visible = e.target.checked)); if (!e.target.checked) tc.detach(); };
$('unlit').onchange = (e) => { amb.intensity = e.target.checked ? 3.2 : 1.15; sun.intensity = e.target.checked ? 0 : 1.6; };
$('wire').onchange = (e) => allMats.forEach((m) => (m.wireframe = e.target.checked));
function opacity(id, vid, apply) {
  $(id).oninput = (e) => { $(vid).textContent = (+e.target.value).toFixed(2).replace(/0$/, ''); apply(+e.target.value); };
}
opacity('aliceOpa', 'aliceOpaV', (v) => aliceMeshes.forEach((m) => { m.material.transparent = v < 1; m.material.opacity = v; m.material.depthWrite = v >= 1; m.material.needsUpdate = true; }));
opacity('bikeOpa', 'bikeOpaV', (v) => { const m = bikeGroup.userData.mat; m.transparent = v < 1; m.opacity = v; m.depthWrite = v >= 1; m.needsUpdate = true; });

addEventListener('keydown', (e) => {
  if (e.target.tagName === 'INPUT' || e.target.tagName === 'TEXTAREA') return;
  const k = e.key.toLowerCase();
  if ((e.ctrlKey || e.metaKey) && k === 'z') { e.preventDefault(); undo(); }
  else if ((e.ctrlKey || e.metaKey) && k === 'y') { e.preventDefault(); redo(); }
  else if (k === 'r') setMode('rotate');
  else if (k === 't') setMode('move');
  else if (k === 'm') $('mirror').click();
  else if (k === 'escape') select(null);
});

// ---------------------------------------------------------------------------------------------------- rough seat preset
// Targets are in the bike frame (game units, +Z forward, +X to the rider's left). They are estimates read off the mesh
// (see BIKE_POINTS below); the point of the tool is that the user moves them.
// Read off the bike mesh (tools: slice it by z): grips (+-0.31, 0.80, 0.35); the saddle dips to y 0.72 at z -0.3..-0.2; the pegs are the
// low side points (+-0.21, 0.40, 0.06). Hand and foot targets are the WRIST and ANKLE, a little above and behind the grip / peg.
const BIKE_POINTS = { handL: [0.31, 0.84, 0.31], handR: [-0.31, 0.84, 0.31], footL: [0.22, 0.50, -0.02], footR: [-0.22, 0.50, -0.02],
                      rider: [0, 0.30, -0.28], hipsDown: 0.19, lean: 24 };
function seatPreset() {
  setPose({});
  const P = BIKE_POINTS;
  rider = P.rider.slice(); applyRider();
  // sit: the pelvis drops (metres in the rig) and the body leans forward over the tank
  bones[0].position.y -= P.hipsDown;
  const lean = (name, deg) => { const i = idxOf[name]; const Rx = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(1, 0, 0), THREE.MathUtils.degToRad(deg)); setRigQuat(i, Rx.multiply(rigQuat(i))); };
  lean('Spine', P.lean * 0.5); lean('Spine1', P.lean * 0.3); lean('Spine2', P.lean * 0.2);
  lean('Head', -P.lean * 0.8);
  aliceRoot.updateMatrixWorld(true);
  for (const k of ['footL', 'footR', 'handL', 'handR']) {
    const t = new THREE.Vector3(...P[k]);
    endKeep = rigQuat(IK[k].ids[2]);
    for (let it = 0; it < 3; it++) solveIK(k, t);     // a second and third pass settle the bend
  }
  endKeep = null;
  refreshUI(); commit(); say('rough seat: now move the blue targets onto the bars and pegs');
}
$('seat').onclick = seatPreset;

// ---------------------------------------------------------------------------------------------------- frame loop
const lp = lines.geometry.attributes.position;
const tmp = new THREE.Vector3(), tmp2 = new THREE.Vector3();
function frame() {
  requestAnimationFrame(frame);
  aliceRoot.updateMatrixWorld(true);
  for (const [k, v] of Object.entries(IK)) {
    if (dragging && sel && sel.kind === 'ik' && sel.k === k) continue;
    bones[v.ids[2]].getWorldPosition(v.mesh.position);
  }
  let n = 0;
  for (let i = 1; i < N; i++) {
    bones[parentOf[i]].getWorldPosition(tmp); bones[i].getWorldPosition(tmp2);
    lp.setXYZ(n++, tmp.x, tmp.y, tmp.z); lp.setXYZ(n++, tmp2.x, tmp2.y, tmp2.z);
  }
  lp.needsUpdate = true;
  orbit.update();
  renderer.render(scene, camera);
}

// start from the last session if there is one
try {
  const s = localStorage.getItem(KEY);
  if (s) { setPose(JSON.parse(s)); lastCommitted = JSON.stringify(getPose()); say('restored your last pose'); }
} catch (e) {}
$('json').value = JSON.stringify(getPose());
refreshUI();
frame();

// hooks for the parity test (tools/check_pose_parity.py) and for screenshots
window.poser = {
  getPose, setPose, select, setView, seatPreset,
  skinned() {                                   // every part's vertices after skinning, in the rig's metre frame
    aliceRoot.updateMatrixWorld(true);
    skeleton.update();
    const v = new THREE.Vector3(), out = [];
    for (const m of aliceMeshes) {
      const n = m.geometry.attributes.position.count, a = new Array(n * 3);
      for (let i = 0; i < n; i++) { m.applyBoneTransform(i, v.fromBufferAttribute(m.geometry.attributes.position, i)); a[i * 3] = v.x; a[i * 3 + 1] = v.y; a[i * 3 + 2] = v.z; }
      out.push(a);
    }
    return out;
  },
  screenOf(kind, id) {                          // pixel position of a bone dot or a target (tests, and anything that wants to point at one)
    const o = kind === 'ik' ? IK[id].mesh : bones[idxOf[id]];
    const v = o.getWorldPosition(new THREE.Vector3()).project(camera), r = canvas.getBoundingClientRect();
    return [r.left + (v.x + 1) / 2 * r.width, r.top + (1 - v.y) / 2 * r.height];
  },
  dragIK(k, pos) {                              // what dragging a target does, without the mouse: place it, solve, mirror, commit
    select({ kind: 'ik', k });
    endKeep = rigQuat(IK[k].ids[2]);
    IK[k].mesh.position.set(...pos);
    tc.dispatchEvent({ type: 'dragging-changed', value: true });
    tc.dispatchEvent({ type: 'objectChange' });
    tc.dispatchEvent({ type: 'dragging-changed', value: false });
  },
  state: () => ({ sel, mode, undo: undoStack.length, redo: redoStack.length }),
  ready: true,
};
