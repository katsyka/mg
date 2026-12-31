(() => {
  const canvas = document.getElementById("goat-canvas");
  if (!canvas) return;

  const gl = canvas.getContext("webgl2", { antialias: false, alpha: false });
  let progress = 0;
  let targetProgress = 0;
  let vel = 0;
  let dpr = Math.min(window.devicePixelRatio || 1, 2);
  let isLandscape = window.innerWidth >= window.innerHeight;
  let tex = null;
  let imgW = 1920;
  let imgH = 1080;
  let loadedKind = null;

  const vsSrc = `#version 300 es
  in vec2 a_pos;
  out vec2 v_uv;
  void main() {
    v_uv = a_pos * 0.5 + 0.5;
    v_uv.y = 1.0 - v_uv.y;
    gl_Position = vec4(a_pos, 0.0, 1.0);
  }`;

  const fsSrc = `#version 300 es
  precision highp float;
  in vec2 v_uv;
  out vec4 outColor;

  uniform sampler2D u_tex;
  uniform vec2 u_res;
  uniform vec2 u_imgSize;
  uniform float u_progress;
  uniform float u_time;
  uniform float u_dpr;
  uniform float u_vel;

  vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
  }

  float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
  }

  float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
  }

  float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    mat2 rot = mat2(0.8, 0.6, -0.6, 0.8);
    for (int i = 0; i < 4; i++) {
      v += a * noise(p);
      p = rot * p * 2.03;
      a *= 0.5;
    }
    return v;
  }

  // Smooth minimum for liquid metaball surface tension
  float smin(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
  }

  vec2 coverUV(vec2 uv, vec2 res, vec2 imgSize) {
    float rs = res.x / max(res.y, 1.0);
    float ri = imgSize.x / max(imgSize.y, 1.0);
    vec2 scale = rs > ri ? vec2(1.0, ri / rs) : vec2(rs / ri, 1.0);
    vec2 anchor = vec2(0.88, 0.94);
    return (uv - anchor) * scale + anchor;
  }

  void main() {
    vec2 px = v_uv * u_res;
    vec2 uv = clamp(coverUV(v_uv, u_res, u_imgSize), 0.001, 0.999);

    vec3 fullColor = texture(u_tex, uv).rgb;

    // Pure 1-bit binary black & white (ONLY #000000 and #FFFFFF, zero gray)
    vec2 texel = 1.5 / u_imgSize;
    vec3 blur = (
      texture(u_tex, clamp(uv + vec2(texel.x, 0.0), 0.001, 0.999)).rgb +
      texture(u_tex, clamp(uv - vec2(texel.x, 0.0), 0.001, 0.999)).rgb +
      texture(u_tex, clamp(uv + vec2(0.0, texel.y), 0.001, 0.999)).rgb +
      texture(u_tex, clamp(uv - vec2(0.0, texel.y), 0.001, 0.999)).rgb
    ) * 0.25;
    vec3 sharp = clamp(fullColor + (fullColor - blur) * 0.95, 0.0, 1.0);
    float luma = dot(sharp, vec3(0.299, 0.587, 0.114));

    float titleMask = smoothstep(0.64, 0.24, v_uv.x) * smoothstep(0.48, 0.16, v_uv.y);
    float thresh = 0.47 + titleMask * 0.45;
    float bwBit = step(thresh, luma);
    vec3 pureBW = vec3(bwBit);

    if (u_progress <= 0.001) {
      outColor = vec4(pureBW, 1.0);
      return;
    }
    if (u_progress >= 0.999) {
      outColor = vec4(fullColor, 1.0);
      return;
    }

    // Recursive Inigo Quilez domain warping (q -> r) for true viscous liquid puddles & tendrils
    vec2 fp = px * (0.0042 / u_dpr);
    vec2 q = vec2(
      fbm(fp + vec2(0.0, 0.0) + u_time * 0.11),
      fbm(fp + vec2(5.2, 1.3) - u_time * 0.09)
    );
    vec2 r = vec2(
      fbm(fp + 3.4 * q + vec2(1.7, 9.2) + 0.18 * u_time),
      fbm(fp + 3.4 * q + vec2(8.3, 2.8) - 0.15 * u_time)
    );
    float slosh = 135.0 + u_vel * 75.0;
    vec2 warpedPx = px + (r - 0.5) * slosh * u_dpr;

    // 1-in-100px nucleation grid with strong metaball surface-tension bridging
    float cellSize = 100.0 * u_dpr;
    vec2 cell = floor(warpedPx / cellSize);

    float minDist = 9999.0;
    for (int y = -1; y <= 1; y++) {
      for (int x = -1; x <= 1; x++) {
        vec2 nb = cell + vec2(float(x), float(y));
        vec2 rnd = hash22(nb);
        vec2 seedPos = (nb + 0.15 + rnd * 0.70) * cellSize;
        float delay = rnd.x * 0.28;
        float localP = clamp((u_progress - delay) / (1.0 - delay), 0.0, 1.0);
        float radius = pow(localP, 1.38) * (cellSize * 1.32);
        float d = length(warpedPx - seedPos) - radius;
        minDist = smin(minDist, d, 68.0 * u_dpr);
      }
    }

    // Physical liquid meniscus refraction + specular rim via screen-space derivatives
    float mask = 1.0 - smoothstep(-1.4 * u_dpr, 1.4 * u_dpr, minDist);
    vec2 grad = vec2(dFdx(minDist), dFdy(minDist));
    float gLen = length(grad) + 1e-4;
    vec2 normal = grad / gLen;
    float edgeBand = exp(-abs(minDist) / (12.0 * u_dpr));

    vec2 refractUV = clamp(uv - normal * edgeBand * 0.014 * mask, 0.001, 0.999);
    vec3 refractedColor = texture(u_tex, refractUV).rgb;

    // Crisp specular water-drop highlight strictly on the curved meniscus edge
    vec2 lightDir = normalize(vec2(-0.6, -0.8));
    float spec = pow(max(0.0, dot(normal, lightDir)), 5.0) * edgeBand * mask;
    refractedColor = clamp(refractedColor + vec3(0.28) * spec, 0.0, 1.0);

    vec3 finalCol = mix(pureBW, refractedColor, mask);
    outColor = vec4(finalCol, 1.0);
  }`;

  function compile(type, src) {
    const s = gl.createShader(type);
    gl.shaderSource(s, src);
    gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {
      console.error(gl.getShaderInfoLog(s));
      return null;
    }
    return s;
  }

  let prog = null;
  let uRes, uImgSize, uProg, uTime, uDpr, uVel;

  if (gl) {
    const vs = compile(gl.VERTEX_SHADER, vsSrc);
    const fs = compile(gl.FRAGMENT_SHADER, fsSrc);
    if (vs && fs) {
      prog = gl.createProgram();
      gl.attachShader(prog, vs);
      gl.attachShader(prog, fs);
      gl.linkProgram(prog);
      const buf = gl.createBuffer();
      gl.bindBuffer(gl.ARRAY_BUFFER, buf);
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1, -1, 1, -1, -1, 1, 1, 1]), gl.STATIC_DRAW);
      const loc = gl.getAttribLocation(prog, "a_pos");
      gl.enableVertexAttribArray(loc);
      gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);

      uRes = gl.getUniformLocation(prog, "u_res");
      uImgSize = gl.getUniformLocation(prog, "u_imgSize");
      uProg = gl.getUniformLocation(prog, "u_progress");
      uTime = gl.getUniformLocation(prog, "u_time");
      uDpr = gl.getUniformLocation(prog, "u_dpr");
      uVel = gl.getUniformLocation(prog, "u_vel");
    }
  }

  function loadGoatTexture(wide) {
    const kind = wide ? "wide" : "tall";
    if (loadedKind === kind) return;
    loadedKind = kind;

    const img = new Image();
    img.src = wide ? "assets/goat-wide.jpg?v=2" : "assets/goat-tall.jpg?v=2";
    img.onload = () => {
      imgW = img.naturalWidth;
      imgH = img.naturalHeight;
      if (!gl) {
        drawFallback(img);
        return;
      }
      if (!tex) tex = gl.createTexture();
      gl.bindTexture(gl.TEXTURE_2D, tex);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, img);
    };
  }

  function drawFallback(img) {
    const ctx = canvas.getContext("2d");
    if (!ctx) return;
    canvas.width = canvas.clientWidth;
    canvas.height = canvas.clientHeight;
    ctx.drawImage(img, 0, 0, canvas.width, canvas.height);
  }

  function resize() {
    dpr = Math.min(window.devicePixelRatio || 1, 2);
    const w = Math.max(1, Math.floor(canvas.clientWidth * dpr));
    const h = Math.max(1, Math.floor(canvas.clientHeight * dpr));
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
    }
    const nowLandscape = window.innerWidth >= window.innerHeight;
    if (nowLandscape !== isLandscape || !loadedKind) {
      isLandscape = nowLandscape;
      loadGoatTexture(isLandscape);
    }
  }

  window.addEventListener("resize", resize);
  resize();

  window.MG_HERO = {
    setProgress(p) {
      targetProgress = Math.max(0, Math.min(1, p));
    },
    snapProgress(p) {
      const clamped = Math.max(0, Math.min(1, p));
      progress = clamped;
      targetProgress = clamped;
    },
    resize
  };

  function tick(now) {
    const cw = Math.max(1, Math.floor(canvas.clientWidth * dpr));
    const ch = Math.max(1, Math.floor(canvas.clientHeight * dpr));
    if (canvas.width !== cw || canvas.height !== ch) {
      resize();
    }
    vel += (Math.min(1.5, Math.abs(targetProgress - progress) * 14.0) - vel) * 0.12;
    progress += (targetProgress - progress) * 0.14;
    if (gl && prog && tex) {
      gl.viewport(0, 0, canvas.width, canvas.height);
      gl.useProgram(prog);
      gl.uniform2f(uRes, canvas.width, canvas.height);
      gl.uniform2f(uImgSize, imgW, imgH);
      gl.uniform1f(uProg, progress);
      gl.uniform1f(uTime, now * 0.001);
      gl.uniform1f(uDpr, dpr);
      gl.uniform1f(uVel, vel);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    }
    requestAnimationFrame(tick);
  }
  requestAnimationFrame(tick);
})();
