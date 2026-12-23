#version 460 core

in vec2 v_texCoord;
out vec4 FragColor;

uniform sampler2D t_texA;
uniform sampler2D t_texB;
uniform sampler2D t_texC;

// 0 = dark academic canvas with drifting isolines
// 1 = fullscreen single view (t_texA)
// 2 = horizontal split wipe (t_texA left, t_texB right)
// 3 = dual framed side-by-side panels (t_texA left, t_texB right)
// 4 = procedural 2D JFA+1 step-wave animation
// 5 = triple framed side-by-side panels (t_texA, t_texB, t_texC)
uniform int u_mode;
uniform vec2 u_resolution;
uniform float u_time;
uniform float u_fade;
uniform float u_vignette;
uniform float u_zoom;
uniform float u_splitPos;
uniform float u_jfaPhase;
uniform float u_panelABlend;

// Normalized GL UV bounds (xMin, yMin, xMax, yMax) for modes 3, 4, and 5.
uniform vec4 u_rectA;
uniform vec4 u_rectB;
uniform vec4 u_rectC;
// Source UV crop bounds (xMin, yMin, xMax, yMax) for modes 3 and 5.
uniform vec4 u_uvCropA;
uniform vec4 u_uvCropB;
uniform vec4 u_uvCropC;

float smin(float a, float b, float k)
{
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}

float sdCircle(vec2 p, float r)
{
    return length(p) - r;
}

float sdCapsule(vec2 p, vec2 a, vec2 b, float r)
{
    vec2 pa = p - a;
    vec2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-6), 0.0, 1.0);
    return length(pa - ba * h) - r;
}

// Clean 2D circle used for the procedural JFA+1 visualization.
float sceneSdf2D(vec2 p)
{
    return sdCircle(p, 0.30);
}

// Analytical background field for the minimalist dark academic canvas.
vec3 drawAcademicCanvas(vec2 uv, float t)
{
    float aspect = u_resolution.x / max(u_resolution.y, 1.0);
    vec2 p = (uv - 0.5) * vec2(aspect, 1.0);

    vec3 colTop = vec3(0.035, 0.047, 0.067);     // #090C11
    vec3 colBot = vec3(0.059, 0.078, 0.114);     // #0F141D
    vec3 base = mix(colBot, colTop, clamp(uv.y, 0.0, 1.0));

    float rad = length(p * vec2(0.85, 1.15));
    base += vec3(0.014, 0.028, 0.045) * (1.0 - smoothstep(0.0, 0.95, rad));

    // Faint drifting mathematical metaball SDF isoline rings.
    vec2 c1 = vec2(-0.42 + 0.04 * sin(t * 0.23), 0.12 + 0.03 * cos(t * 0.19));
    vec2 c2 = vec2(0.38 + 0.05 * cos(t * 0.17), -0.10 + 0.04 * sin(t * 0.21));
    vec2 c3 = vec2(0.05 + 0.03 * sin(t * 0.15 + 1.4), 0.02 + 0.03 * cos(t * 0.25));
    float d = smin(sdCircle(p - c1, 0.20), sdCircle(p - c2, 0.24), 0.26);
    d = smin(d, sdCircle(p - c3, 0.13), 0.22);

    float spacing = 0.065;
    float w = abs(fract(d / spacing + 0.5) - 0.5);
    float px = fwidth(d / spacing) * 1.1;
    float iso = 1.0 - smoothstep(0.0, max(px, 0.015), w);

    // Highlight zero contour very subtly.
    float zeroLine = 1.0 - smoothstep(0.0, max(fwidth(d) * 1.35, 0.0022), abs(d));

    vec3 lineCol = vec3(0.22, 0.65, 0.88);
    float mask = 1.0 - smoothstep(0.18, 1.15, rad);
    base = mix(base, lineCol, iso * 0.075 * mask);
    base = mix(base, vec3(0.32, 0.78, 0.98), zeroLine * 0.12 * mask);

    // Subtle dot grid for academic precision.
    vec2 gridUv = p * 18.0;
    vec2 gv = abs(fract(gridUv - 0.5) - 0.5);
    float dotMask = 1.0 - smoothstep(0.0, 0.06, length(gv));
    base += vec3(0.03, 0.04, 0.055) * dotMask * 0.22;

    return base;
}

vec3 applyVignette(vec3 col, vec2 uv, float strength)
{
    if (strength <= 0.0001) return col;
    vec2 q = uv - 0.5;
    float r = dot(q, q);
    float vig = 1.0 - strength * smoothstep(0.14, 0.72, r);
    return col * vig;
}

vec2 zoomUv(vec2 uv, float zoom)
{
    return (uv - 0.5) / max(zoom, 0.5) + 0.5;
}

vec3 drawDualPanels(vec2 uv)
{
    vec3 col = drawAcademicCanvas(uv, u_time);

    // Panel A
    if (uv.x >= u_rectA.x && uv.x <= u_rectA.z && uv.y >= u_rectA.y && uv.y <= u_rectA.w)
    {
        vec2 local = (uv - u_rectA.xy) / max(u_rectA.zw - u_rectA.xy, vec2(1e-5));
        vec2 srcUv = mix(u_uvCropA.xy, u_uvCropA.zw, local);
        vec3 colA = texture(t_texA, clamp(srcUv, 0.0, 1.0)).rgb;
        if (u_panelABlend > 0.001)
        {
            vec3 colB = texture(t_texB, clamp(srcUv, 0.0, 1.0)).rgb;
            col = mix(colA, colB, clamp(u_panelABlend, 0.0, 1.0));
        }
        else
        {
            col = colA;
        }
    }

    // Panel B
    if (uv.x >= u_rectB.x && uv.x <= u_rectB.z && uv.y >= u_rectB.y && uv.y <= u_rectB.w)
    {
        vec2 local = (uv - u_rectB.xy) / max(u_rectB.zw - u_rectB.xy, vec2(1e-5));
        vec2 srcUv = mix(u_uvCropB.xy, u_uvCropB.zw, local);
        col = texture(t_texB, clamp(srcUv, 0.0, 1.0)).rgb;
    }

    // Crisp 1.5 px borders around both panels.
    vec2 px = 1.0 / max(u_resolution, vec2(1.0));
    vec3 borderCol = vec3(0.24, 0.31, 0.42);
    float bHalf = 1.25;

    for (int i = 0; i < 2; ++i)
    {
        vec4 r = (i == 0) ? u_rectA : u_rectB;
        float dxOut = max(r.x - uv.x, uv.x - r.z);
        float dyOut = max(r.y - uv.y, uv.y - r.w);
        float outsideDist = max(dxOut, dyOut);
        float inBox = (uv.x >= r.x - px.x * bHalf && uv.x <= r.z + px.x * bHalf &&
                       uv.y >= r.y - px.y * bHalf && uv.y <= r.w + px.y * bHalf) ? 1.0 : 0.0;
        float dxIn = min(abs(uv.x - r.x), abs(uv.x - r.z)) / px.x;
        float dyIn = min(abs(uv.y - r.y), abs(uv.y - r.w)) / px.y;
        float edgeDist = min(dxIn, dyIn);
        float border = inBox * (1.0 - smoothstep(bHalf - 0.5, bHalf + 0.5, edgeDist));
        if (outsideDist < px.x * (bHalf + 0.5))
        {
            col = mix(col, borderCol, border);
        }
    }

    return col;
}

vec3 drawPanelBorder(vec3 col, vec2 uv, vec4 r)
{
    vec2 px = 1.0 / max(u_resolution, vec2(1.0));
    vec3 borderCol = vec3(0.24, 0.31, 0.42);
    float bHalf = 1.25;
    float dxOut = max(r.x - uv.x, uv.x - r.z);
    float dyOut = max(r.y - uv.y, uv.y - r.w);
    float outsideDist = max(dxOut, dyOut);
    float inBox = (uv.x >= r.x - px.x * bHalf && uv.x <= r.z + px.x * bHalf &&
                   uv.y >= r.y - px.y * bHalf && uv.y <= r.w + px.y * bHalf) ? 1.0 : 0.0;
    float dxIn = min(abs(uv.x - r.x), abs(uv.x - r.z)) / px.x;
    float dyIn = min(abs(uv.y - r.y), abs(uv.y - r.w)) / px.y;
    float edgeDist = min(dxIn, dyIn);
    float border = inBox * (1.0 - smoothstep(bHalf - 0.5, bHalf + 0.5, edgeDist));
    if (outsideDist < px.x * (bHalf + 0.5))
    {
        col = mix(col, borderCol, border);
    }
    return col;
}

vec3 drawTriplePanels(vec2 uv)
{
    vec3 col = drawAcademicCanvas(uv, u_time);

    if (uv.x >= u_rectA.x && uv.x <= u_rectA.z && uv.y >= u_rectA.y && uv.y <= u_rectA.w)
    {
        vec2 local = (uv - u_rectA.xy) / max(u_rectA.zw - u_rectA.xy, vec2(1e-5));
        col = texture(t_texA, clamp(mix(u_uvCropA.xy, u_uvCropA.zw, local), 0.0, 1.0)).rgb;
    }
    if (uv.x >= u_rectB.x && uv.x <= u_rectB.z && uv.y >= u_rectB.y && uv.y <= u_rectB.w)
    {
        vec2 local = (uv - u_rectB.xy) / max(u_rectB.zw - u_rectB.xy, vec2(1e-5));
        col = texture(t_texB, clamp(mix(u_uvCropB.xy, u_uvCropB.zw, local), 0.0, 1.0)).rgb;
    }
    if (uv.x >= u_rectC.x && uv.x <= u_rectC.z && uv.y >= u_rectC.y && uv.y <= u_rectC.w)
    {
        vec2 local = (uv - u_rectC.xy) / max(u_rectC.zw - u_rectC.xy, vec2(1e-5));
        col = texture(t_texC, clamp(mix(u_uvCropC.xy, u_uvCropC.zw, local), 0.0, 1.0)).rgb;
    }

    col = drawPanelBorder(col, uv, u_rectA);
    col = drawPanelBorder(col, uv, u_rectB);
    col = drawPanelBorder(col, uv, u_rectC);
    return col;
}

bool isCircleSeed(vec2 cIdx, float gridN, float voxelWorld)
{
    vec2 centerUv = (cIdx + 0.5) / gridN;
    vec2 p = (centerUv - 0.5) * 1.15;
    return abs(sceneSdf2D(p)) <= voxelWorld * 0.95;
}

// Evaluate distance to the nearest seed reachable on the stride-k sublattice.
// Returns found=false when no seed aligns with this cell at step k.
bool evalSublatticeJfa(vec2 cellIdx, vec2 pDisc, int jumpK, float gridN, float voxelWorld, out float outDist)
{
    int gridI = int(gridN);
    vec2 rem = mod(cellIdx, vec2(float(jumpK)));
    int count = gridI / jumpK;
    float bestSq = 1e9;
    bool found = false;

    for (int m = 0; m < 16; ++m)
    {
        if (m >= count) break;
        float cx = rem.x + float(m * jumpK);
        for (int n = 0; n < 16; ++n)
        {
            if (n >= count) break;
            float cy = rem.y + float(n * jumpK);
            vec2 cIdx = vec2(cx, cy);
            if (isCircleSeed(cIdx, gridN, voxelWorld))
            {
                vec2 sp = ((cIdx + 0.5) / gridN - 0.5) * 1.15;
                float dSq = dot(pDisc - sp, pDisc - sp);
                if (dSq < bestSq)
                {
                    bestSq = dSq;
                    found = true;
                }
            }
        }
    }

    outDist = found ? sqrt(bestSq) : 0.0;
    return found;
}

// Evaluate one discrete JFA+1 pass index in [0..6] on the 64x64 grid.
// Steps: k = 32, 16, 8, 4, 2, 1, +1 (log2(64) + 1 = 7 passes).
vec3 evalJfaPassColor(int passIdx, vec2 cellIdx, vec2 pDisc, float dDisc, float gridN, float voxelWorld, vec3 unvisited)
{
    int jumpK = (passIdx == 6) ? 1 : (32 >> passIdx);
    float absDist = abs(dDisc);
    bool visited = true;

    if (jumpK >= 4)
    {
        float approxDist = 0.0;
        visited = evalSublatticeJfa(cellIdx, pDisc, jumpK, gridN, voxelWorld, approxDist);
        absDist = approxDist;
    }

    if (!visited)
    {
        return unvisited;
    }

    float normD = clamp(absDist / 0.48, 0.0, 1.0);
    vec3 insideCol = mix(vec3(0.09, 0.47, 0.92), vec3(0.03, 0.12, 0.34), normD);
    vec3 outsideCol = mix(vec3(0.92, 0.48, 0.16), vec3(0.24, 0.10, 0.05), normD);
    vec3 col = (dDisc < 0.0) ? insideCol : outsideCol;

    // Slight discrete quantization decreases from coarse jumps to JFA+1 refinement.
    float quantLevels[7] = float[](12.0, 18.0, 26.0, 38.0, 56.0, 96.0, 180.0);
    float qL = quantLevels[passIdx];
    float bandStep = 0.045;
    float qSigned = sign(dDisc) * (floor(absDist * qL + 0.5) / qL);
    float qWave = abs(fract(qSigned / bandStep + 0.5) - 0.5);
    float qIso = 1.0 - smoothstep(0.035, 0.11, qWave);
    col = mix(col, col * 0.48, qIso * 0.62);

    return col;
}

// Procedural 2D JFA+1 coarse-to-fine visualization placed inside u_rectB.
vec3 drawJfaAnimation(vec2 uv)
{
    vec3 bg = drawAcademicCanvas(uv, u_time * 0.6);

    vec2 boxMin = u_rectB.xy;
    vec2 boxMax = u_rectB.zw;

    if (uv.x < boxMin.x || uv.x > boxMax.x || uv.y < boxMin.y || uv.y > boxMax.y)
    {
        return bg;
    }

    vec2 gUv = (uv - boxMin) / max(boxMax - boxMin, vec2(1e-5));
    const float gridN = 64.0;
    vec2 cellF = gUv * gridN;
    vec2 cellIdx = floor(cellF);
    vec2 cellFrac = fract(cellF);
    vec2 cellCenterUv = (cellIdx + 0.5) / gridN;

    // Evaluate SDF at discrete voxel center and continuous position.
    vec2 pDisc = (cellCenterUv - 0.5) * 1.15;
    vec2 pCont = (gUv - 0.5) * 1.15;
    float dDisc = sceneSdf2D(pDisc);
    float dCont = sceneSdf2D(pCont);
    float voxelWorld = 1.15 / gridN;

    // Four tutorial stages across u_jfaPhase [0.0, 1.0]:
    // [0.00, 0.20] Stage 1: Input polygonal mesh contour + vertices on empty grid
    // [0.20, 0.40] Stage 2: Voxelize surface into discrete cyan seed shell
    // [0.40, 0.84] Stage 3: 7 discrete JFA+1 passes (k = 32, 16, 8, 4, 2, 1, +1)
    // [0.84, 1.00] Stage 4: Smooth resolved signed distance volume
    float phase = clamp(u_jfaPhase, 0.0, 1.0);
    float meshFade = smoothstep(0.0, 0.08, phase);
    float seedReveal = smoothstep(0.20, 0.34, phase);
    float passT = clamp((phase - 0.40) / 0.44, 0.0, 1.0);
    float passFloat = passT * 7.0;
    int passIdx = min(int(floor(passFloat)), 6);
    float passLocal = fract(passFloat);
    float resolveBlend = smoothstep(0.84, 0.94, phase);

    bool isSeed = isCircleSeed(cellIdx, gridN, voxelWorld);

    float normCont = clamp(abs(dCont) / 0.48, 0.0, 1.0);
    vec3 fieldCont = (dCont < 0.0)
        ? mix(vec3(0.09, 0.47, 0.92), vec3(0.03, 0.12, 0.34), normCont)
        : mix(vec3(0.92, 0.48, 0.16), vec3(0.24, 0.10, 0.05), normCont);

    float bandStep = 0.045;
    float cWave = abs(fract(dCont / bandStep + 0.5) - 0.5);
    float cIso = 1.0 - smoothstep(0.025, 0.08, cWave);
    fieldCont = mix(fieldCont, fieldCont * 0.45, cIso * 0.68);

    // Dark slate base for unvisited voxels.
    vec3 unvisited = vec3(0.055, 0.070, 0.098);
    vec3 cellCol = unvisited;

    if (phase >= 0.40)
    {
        float blendT = smoothstep(0.0, 0.35, passLocal);
        vec3 prevCol = (passIdx == 0)
            ? unvisited
            : evalJfaPassColor(passIdx - 1, cellIdx, pDisc, dDisc, gridN, voxelWorld, unvisited);
        vec3 currCol = evalJfaPassColor(passIdx, cellIdx, pDisc, dDisc, gridN, voxelWorld, unvisited);
        cellCol = (phase >= 0.84)
            ? evalJfaPassColor(6, cellIdx, pDisc, dDisc, gridN, voxelWorld, unvisited)
            : mix(prevCol, currCol, blendT);
    }

    // Subtle interior tint during Stage 1 so the mesh silhouette reads instantly.
    if (phase < 0.25 && dCont < 0.0)
    {
        float tint = 0.14 * meshFade * (1.0 - smoothstep(0.18, 0.25, phase));
        cellCol = mix(cellCol, vec3(0.22, 0.45, 0.68), tint);
    }

    // Highlight active jump stride lattice to reinforce coarse-to-fine step k.
    if (phase >= 0.40 && phase < 0.84)
    {
        int jumpK = (passIdx == 6) ? 1 : (32 >> passIdx);
        if (jumpK >= 2)
        {
            float kF = float(jumpK);
            vec2 modCell = mod(cellIdx, vec2(kF));
            bool onLattice = (modCell.x < 0.5 && modCell.y < 0.5);
            if (onLattice)
            {
                float pulse = sin(passLocal * 3.14159265);
                cellCol = mix(cellCol, vec3(0.88, 0.96, 1.0), 0.32 * pulse);
            }
        }
        else
        {
            // Subtle cyan boundary shimmer on the final k = 1 and JFA+1 passes.
            float pulse = sin(passLocal * 3.14159265) * 0.16;
            cellCol = mix(cellCol, vec3(0.22, 0.74, 0.97), pulse * (1.0 - smoothstep(0.0, 0.08, abs(dDisc))));
        }
    }

    // Seed shell highlight (Stage 2 onward, softens in Stage 4).
    vec3 seedCol = vec3(0.22, 0.74, 0.97); // #38BDF8
    if (isSeed && phase >= 0.20)
    {
        float shellAlpha = seedReveal * (1.0 - 0.78 * resolveBlend);
        cellCol = mix(cellCol, seedCol, shellAlpha);
    }

    // Blend discrete grid into smooth SDF in Stage 4.
    vec3 outCol = mix(cellCol, fieldCont, resolveBlend);

    // Subtle discrete voxel grid lines.
    vec2 gDist = min(cellFrac, 1.0 - cellFrac);
    float gridLine = 1.0 - smoothstep(0.0, 0.06, min(gDist.x, gDist.y));
    outCol = mix(outCol, vec3(0.02, 0.03, 0.045), gridLine * mix(0.45, 0.12, resolveBlend));

    // Stage 1: sharp white/cyan polygonal edge contour + sample vertex markers.
    float zeroCont = 1.0 - smoothstep(0.0, 0.0085, abs(dCont));
    float contourStrength = mix(0.95 * meshFade, 0.35 + 0.65 * resolveBlend, seedReveal);
    outCol = mix(outCol, vec3(0.98, 0.99, 1.0), zeroCont * contourStrength);

    if (phase < 0.28)
    {
        // Draw crisp circular vertex dots evenly spaced around the r = 0.30 circle.
        float stepA = 6.2831853 / 16.0;
        float nearestA = round(atan(pCont.y, pCont.x) / stepA) * stepA;
        vec2 vPos = 0.30 * vec2(cos(nearestA), sin(nearestA));
        float vtx = 1.0 - smoothstep(0.012, 0.016, length(pCont - vPos));
        float vtxAlpha = meshFade * (1.0 - smoothstep(0.18, 0.28, phase));
        outCol = mix(outCol, vec3(0.22, 0.74, 0.97), vtx * 0.95 * vtxAlpha);
    }

    // Crisp outer frame border.
    vec2 px = 1.0 / max(u_resolution, vec2(1.0));
    float dxIn = min(abs(uv.x - boxMin.x), abs(uv.x - boxMax.x)) / px.x;
    float dyIn = min(abs(uv.y - boxMin.y), abs(uv.y - boxMax.y)) / px.y;
    float border = 1.0 - smoothstep(0.75, 1.75, min(dxIn, dyIn));
    outCol = mix(outCol, vec3(0.26, 0.34, 0.46), border);

    return outCol;
}

void main()
{
    vec3 col = vec3(0.0);

    if (u_mode == 0)
    {
        col = drawAcademicCanvas(v_texCoord, u_time);
    }
    else if (u_mode == 1)
    {
        vec2 uv = zoomUv(v_texCoord, u_zoom);
        col = texture(t_texA, clamp(uv, 0.0, 1.0)).rgb;
        col = applyVignette(col, v_texCoord, u_vignette);
    }
    else if (u_mode == 2)
    {
        vec2 uv = zoomUv(v_texCoord, u_zoom);
        vec3 colA = texture(t_texA, clamp(uv, 0.0, 1.0)).rgb;
        vec3 colB = texture(t_texB, clamp(uv, 0.0, 1.0)).rgb;
        float distPx = abs(v_texCoord.x - u_splitPos) * u_resolution.x;
        col = (v_texCoord.x <= u_splitPos) ? colA : colB;
        col = applyVignette(col, v_texCoord, u_vignette);

        // Antialiased divider line with subtle cyan halo.
        float glow = exp(-pow(distPx / 8.0, 2.0)) * 0.28;
        float core = 1.0 - smoothstep(0.75, 1.75, distPx);
        col = mix(col, vec3(0.22, 0.74, 0.97), glow);
        col = mix(col, vec3(0.92, 0.95, 0.98), core);
    }
    else if (u_mode == 3)
    {
        col = drawDualPanels(v_texCoord);
    }
    else if (u_mode == 4)
    {
        col = drawJfaAnimation(v_texCoord);
    }
    else if (u_mode == 5)
    {
        col = drawTriplePanels(v_texCoord);
    }

    col *= clamp(u_fade, 0.0, 1.0);
    FragColor = vec4(col, 1.0);
}
