/* view3d.js - a small WebGL viewer for the level: flat-coloured boxes, an orbit camera, and "as the game sees it" */
import * as L from "./level-lib.mjs";
import { buildMesh, gameCamera } from "./view3d-mesh.mjs";

const VS = "attribute vec3 aPos; attribute vec3 aCol; uniform mat4 uVP; varying vec3 vCol; void main(){ gl_Position = uVP * vec4(aPos,1.0); vCol = aCol; }";
const FS = "precision mediump float; varying vec3 vCol; void main(){ gl_FragColor = vec4(vCol,1.0); }";

/* column-major 4x4 helpers */
const mul = (a, b) => { const o = new Float32Array(16); for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) { let s = 0; for (let k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k]; o[c * 4 + r] = s; } return o; };
const perspective = (fovY, aspect, near, far) => { const f = 1 / Math.tan(fovY / 2), o = new Float32Array(16); o[0] = f / aspect; o[5] = f; o[10] = (far + near) / (near - far); o[11] = -1; o[14] = (2 * far * near) / (near - far); return o; };
function lookAt(e, t, up) {
  let zx = e[0] - t[0], zy = e[1] - t[1], zz = e[2] - t[2]; const zl = Math.hypot(zx, zy, zz) || 1; zx /= zl; zy /= zl; zz /= zl;
  let xx = up[1] * zz - up[2] * zy, xy = up[2] * zx - up[0] * zz, xz = up[0] * zy - up[1] * zx; const xl = Math.hypot(xx, xy, xz) || 1; xx /= xl; xy /= xl; xz /= xl;
  const yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
  return new Float32Array([xx, yx, zx, 0, xy, yy, zy, 0, xz, yz, zz, 0, -(xx * e[0] + xy * e[1] + xz * e[2]), -(yx * e[0] + yy * e[1] + yz * e[2]), -(zx * e[0] + zy * e[1] + zz * e[2]), 1]);
}

export class View3D {
  constructor(canvas) {
    this.canvas = canvas;
    this.gl = canvas.getContext("webgl", { antialias: true, preserveDrawingBuffer: true });
    this.ok = !!this.gl;
    this.yaw = 0.5; this.pitch = 0.75; this.dist = 30; this.target = [0, 0.5, 0];
    this.mode = "orbit";                    /* or "game": the camera the DS game would use from the spawn */
    this.level = null; this.sel = null; this.dirty = true;
    if (!this.ok) return;
    const gl = this.gl;
    const sh = (type, src) => { const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s); if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s)); return s; };
    const prog = gl.createProgram();
    gl.attachShader(prog, sh(gl.VERTEX_SHADER, VS)); gl.attachShader(prog, sh(gl.FRAGMENT_SHADER, FS)); gl.linkProgram(prog);
    this.prog = prog; this.uVP = gl.getUniformLocation(prog, "uVP"); this.aPos = gl.getAttribLocation(prog, "aPos"); this.aCol = gl.getAttribLocation(prog, "aCol");
    this.vbPos = gl.createBuffer(); this.vbCol = gl.createBuffer(); this.ib = gl.createBuffer();
    this.drag = null;
    canvas.addEventListener("pointerdown", (e) => { if (this.mode !== "orbit") return; this.drag = { x: e.clientX, y: e.clientY, pan: e.button === 2 || e.shiftKey }; canvas.setPointerCapture(e.pointerId); });
    canvas.addEventListener("pointermove", (e) => {
      if (!this.drag) return;
      const dx = e.clientX - this.drag.x, dy = e.clientY - this.drag.y; this.drag.x = e.clientX; this.drag.y = e.clientY;
      if (this.drag.pan) {
        const k = this.dist * 0.0018, cy = Math.cos(this.yaw), sy = Math.sin(this.yaw);
        this.target[0] -= (dx * cy) * k; this.target[2] += (dx * sy) * k; this.target[0] -= dy * sy * k; this.target[2] -= dy * cy * k;
      } else { this.yaw -= dx * 0.008; this.pitch = Math.min(1.5, Math.max(0.08, this.pitch + dy * 0.008)); }
      this.dirty = true;
    });
    canvas.addEventListener("pointerup", () => { this.drag = null; });
    canvas.addEventListener("contextmenu", (e) => e.preventDefault());
    canvas.addEventListener("wheel", (e) => { if (this.mode !== "orbit") return; e.preventDefault(); this.dist = Math.min(90, Math.max(4, this.dist * (e.deltaY > 0 ? 1.1 : 0.9))); this.dirty = true; }, { passive: false });
    const loop = () => { if (this.dirty) { this.dirty = false; this.render(); } requestAnimationFrame(loop); };
    requestAnimationFrame(loop);
  }

  setLevel(level, sel) {
    this.level = L.normalize(level); this.sel = sel;
    if (!this.ok) return;
    const gl = this.gl, m = buildMesh(level, sel);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbPos); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(m.pos), gl.DYNAMIC_DRAW);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbCol); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(m.col), gl.DYNAMIC_DRAW);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, this.ib);
    gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, new Uint16Array(m.idx), gl.DYNAMIC_DRAW);
    this.count = m.idx.length;
    this.dirty = true;
  }

  fit() { const lv = this.level; if (!lv) return; this.dist = Math.max(lv.size.w, lv.size.d) * 1.25 + 6; this.target = [0, 0.5, 0]; this.yaw = 0.5; this.pitch = 0.75; this.dirty = true; }
  setMode(mode) { this.mode = mode; this.dirty = true; }

  camera(aspect) {
    const lv = this.level;
    if (this.mode === "game" && lv) {
      /* the DS camera (60 degree field of view), with its boom pulled in when a wall is behind the spawn */
      const g = gameCamera(lv);
      return mul(perspective((60 * Math.PI) / 180, aspect, 0.3, 80), lookAt(g.eye, g.at, [0, 1, 0]));
    }
    const cp = Math.cos(this.pitch), eye = [this.target[0] + this.dist * cp * Math.sin(this.yaw), this.target[1] + this.dist * Math.sin(this.pitch), this.target[2] + this.dist * cp * Math.cos(this.yaw)];
    return mul(perspective((45 * Math.PI) / 180, aspect, 0.3, 300), lookAt(eye, this.target, [0, 1, 0]));
  }

  render() {
    if (!this.ok || !this.level) return;
    const gl = this.gl, c = this.canvas, dpr = Math.min(2, window.devicePixelRatio || 1);
    const w = Math.max(2, Math.round(c.clientWidth * dpr)), h = Math.max(2, Math.round(c.clientHeight * dpr));
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    gl.viewport(0, 0, w, h);
    const sky = (L.THEMES[this.level.theme] || L.THEMES.meadow).sky;
    gl.clearColor(sky[0] / 255 * 1.6, sky[1] / 255 * 1.6, sky[2] / 255 * 1.6, 1);
    gl.enable(gl.DEPTH_TEST); gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
    gl.useProgram(this.prog);
    gl.uniformMatrix4fv(this.uVP, false, this.camera(w / h));
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbPos); gl.enableVertexAttribArray(this.aPos); gl.vertexAttribPointer(this.aPos, 3, gl.FLOAT, false, 0, 0);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbCol); gl.enableVertexAttribArray(this.aCol); gl.vertexAttribPointer(this.aCol, 3, gl.FLOAT, false, 0, 0);
    gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, this.ib);
    gl.drawElements(gl.TRIANGLES, this.count, gl.UNSIGNED_SHORT, 0);
  }

  resize() { this.dirty = true; }
}
