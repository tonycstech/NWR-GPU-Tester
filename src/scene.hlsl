// NWR GPU Tester - 3D scene shaders, compiled at build time.
cbuffer C : register(b0) {
    row_major float4x4 vp, world, lightVp;
    float4 eye;     // xyz, w = loop time in seconds
    float4 color;   // rgb, w = roughness
    float4 par;     // x = samples per pixel, yz = target size, w = hair size, 1 = normal
    float4 par2;    // x = red heat glow, yz = blur direction or first fur layer and layer count, w = own light
    float4 heat;     // x = orange 0..1, y = haze 0..1, z = shake 0..1, w = fire 0..1. camX.w = dark red, camY.w = flame time, camZ.w = cold
    float4 spotB, spot;     // xz = where the GPU and the memory chip stand, w = half their width
    float4 camX, camY, camZ;                                          // where the camera looks, z points back
};
Texture2D noiseT : register(t0); Texture2D<float> shadowT : register(t1); Texture2D tex2 : register(t2); Texture2D tex3 : register(t3);
Texture2D logoT : register(t5); Texture2D<float> wordT : register(t6);      // wordT: GPU in the upper half, MEMORY in the lower
StructuredBuffer<uint> flags : register(t4);
SamplerState wrapS : register(s0); SamplerState clampS : register(s1); SamplerComparisonState cmpS : register(s2);
static const float3 L = float3(0.42, 0.76, 0.50);

struct VI { float3 p : POSITION; float3 n : NORMAL; float3 t : TANGENT; float2 uv : TEXCOORD; };
struct VO { float4 pos : SV_Position; float3 wp : WP; float3 n : NORMAL; float3 t : TANGENT; float2 uv : TEXCOORD; float clip : SV_ClipDistance0; };
VO vsMesh(VI i) {
    VO o; float4 w = mul(float4(i.p, 1), world);
    o.clip = 1;
    o.wp = w.xyz;
    o.pos = mul(w, vp); o.n = mul(float4(i.n, 0), world).xyz; o.t = mul(float4(i.t, 0), world).xyz; o.uv = i.uv; return o;
}
float4 vsShadow(VI i) : SV_Position { return mul(mul(float4(i.p, 1), world), lightVp); }

struct FO { float4 pos : SV_Position; float2 uv : TEXCOORD; };
FO vsFull(uint id : SV_VertexID) { FO o; o.uv = float2((id << 1) & 2, id & 2); o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0.9999, 1); return o; }

float3 skyColor(float3 d) {
    float3 c = lerp(float3(0.150, 0.190, 0.265), float3(0.070, 0.095, 0.155), saturate(d.y * 1.6));
    float up = saturate(d.y * 1.6); c = lerp(c, lerp(float3(0.30, 0.52, 0.86), float3(0.05, 0.14, 0.36), up), camZ.w * 0.9);
    c = lerp(c, lerp(float3(1.05, 0.40, 0.05), float3(0.48, 0.13, 0.015), up), heat.x * 0.92); c = lerp(c, lerp(float3(0.30, 0.018, 0.010), float3(0.07, 0.005, 0.004), up), camX.w * 0.95); c *= lerp(1, float3(0.50, 0.26, 0.22), saturate(heat.w * 2.5) * 0.9);     // flames show best on a darker wall          // the hotter the card, the redder the air
    return c + float3(2.6, 2.3, 1.9) * pow(saturate(dot(d, L)), 90);
}
float shadow(float3 wp, float2 o) {
    float4 s = mul(float4(wp, 1), lightVp); float2 uv = s.xy * float2(0.5, -0.5) + 0.5;
    return shadowT.SampleCmpLevelZero(cmpS, uv + o, s.z - 0.0015);
}
// The lawn is green up to 60 C. It dries in patches and is all straw at 90 C. heat.x ends at 80 C, camX.w at 91 C.
float dryAt(float2 p) { float d = heat.x * 0.48 + camX.w * 0.52, n = noiseT.SampleLevel(wrapS, p * 0.045, 2).x * 0.7 + noiseT.SampleLevel(wrapS, p * 0.21, 2).y * 0.3; return saturate(d * 1.9 - n * 0.9); }
float3 lawn(float dry, float r) { return lerp(lerp(float3(0.045, 0.19, 0.012), float3(0.13, 0.36, 0.030), r), lerp(float3(0.52, 0.36, 0.075), float3(0.80, 0.62, 0.19), r), dry); }
float3 env(float3 p, float3 d) {                                      // cheap reflection of sky and grass
    if (d.y > -0.02) return skyColor(d);
    float k = (p.y + 1.5) / -d.y; return lerp(lawn(saturate(heat.x * 0.48 + camX.w * 0.52), 0.4) * 0.8, skyColor(d), saturate(k * 0.07));
}
// Light sampled many times per pixel. The average hardly changes with the count,
// the work does: this is what puts load on shaders, texture units and memory.
float3 surface(float3 wp, float3 n, float3 v, float3 base, float rough, float2 uv) {
    float3 sum = 0; int cnt = max(1, (int)par.x); float a2 = rough * rough * rough * rough;
    [loop] for (int i = 0; i < cnt; i++) {
        float a = i * 2.3999632, r = sqrt((i + 0.5) / cnt);
        float3 nz = noiseT.SampleLevel(wrapS, uv * (3 + (i & 7)) + float2(a, a * 0.37), 1).xyz - 0.5;
        float3 nn = normalize(n + nz * 0.05), l = normalize(L + float3(cos(a), 0, sin(a)) * r * 0.11), h = normalize(l + v);
        float nl = saturate(dot(nn, l)), nh = saturate(dot(nn, h)), nv = saturate(dot(nn, v)) + 0.05, d = nh * nh * (a2 - 1) + 1;
        float f = 0.05 + 0.95 * pow(1 - saturate(dot(h, v)), 5), vis = shadow(wp + n * 0.02, float2(cos(a), sin(a)) * r * 0.0035);
        float spec = a2 / (3.1416 * d * d) * f / (4 * lerp(nl, 1, 0.3) * nv + 0.05);
        sum += (base * 0.9 + min(spec, 30)) * nl * vis * float3(1.55, 1.45, 1.32) + env(wp, reflect(-v, nn)) * lerp(0.22, 1, pow(1 - saturate(nv), 4)) * lerp(1, base * 2, 0.5) * 0.7;
    }
    return sum / cnt + base * lerp(float3(0.10, 0.10, 0.11), float3(0.22, 0.26, 0.34), n.y * 0.5 + 0.5) + base * (float3(1.1, 0.42, 0.06) * heat.x * (1 - camX.w) + float3(1.5, 0.12, 0.02) * camX.w) * saturate(0.35 - n.z * 0.65);
}
float3 fog(float3 c, float3 wp) { float3 d = wp - eye.xyz; return lerp(skyColor(float3(0, 0, -1)), c, exp(-max(0, length(d) - 7) * 0.085)); }

float4 psMesh(VO i) : SV_Target {
    float3 n = normalize(i.n), t = normalize(i.t), base = color.rgb, e = eye.xyz;
   
    float3 v = normalize(e - i.wp); if (dot(n, v) < 0) n = -n;       // thin parts are seen from both sides
    float3 c = surface(i.wp, n, v, base, color.w, i.uv * float2(8, 1)) + base * par2.w + float3(2.2, 0.34, 0.035) * par2.x;
    return float4(fog(c, i.wp), 1);
}
// The face, drawn with distances to simple shapes, so it stays sharp at every size. p goes from -1 to 1 across
// the ball. Our own drawings, in the style people know from chat programs. Every face is the same set of numbers,
// so eyes, mouth and color can grow from one face into the next.
float cover(float d, float w) { return saturate(0.5 - d / w); }
float oval(float2 p, float2 r) { float k = length(p / r), q = length(p / (r * r)); return k * (k - 1) / max(q, 1e-4); }
float bar(float2 p, float2 a, float2 b, float r) { float2 q = p - a, s = b - a; return length(q - s * saturate(dot(q, s) / dot(s, s))) - r; }
// A line of half width a that bends by b at its ends. A short thick one is a dot, tall makes it an oval.
float bend(float2 p, float a, float b, float r, float tall) {
    p.y /= tall; float x = clamp(p.x, -a, a), u = x / a, f = b * u * u, s = 2 * b * u / a; return min(abs(p.x) < a ? abs(p.y - f) / sqrt(1 + s * s) : 9, length(float2(abs(p.x) - a, p.y - b))) - r;
}
float spiral(float2 p, float turn) { float r = length(p), a = atan2(p.y, p.x) + turn, s = 0.085, k = r / s - a / 6.2831853; return max(abs(frac(k) - 0.5) * s - 0.022, r - 0.235); }
float drop(float2 p, float r) { return p.y > 0 ? oval(p, float2(r * (1 - 0.35 * saturate(p.y / (r * 2))), r * 2.1)) : oval(p, float2(r, r)); }
static const float4 EYE[7] = { float4(0.33, 0.27, 0.14, -0.14), float4(0.28, 0.20, 0.004, 0), float4(0.28, 0.20, 0.004, 0), float4(0.28, 0.16, 0.004, 0), float4(0.36, 0.17, 0.004, 0), float4(0.29, 0.13, 0.004, 0), float4(0.30, 0.06, 0.004, 0) };     // place, half width, bend
static const float2 DOT[7] = { float2(0.042, 1), float2(0.090, 1.55), float2(0.090, 1.55), float2(0.090, 1.50), float2(0.030, 1), float2(0.080, 1.45), float2(0.090, 1.40) };      // thickness, height
static const float4 MOUTH[7] = { float4(-0.42, 0.42, 0.27, 0.045), float4(-0.38, 0.40, 0.21, 0.042), float4(-0.33, 0.34, 0, 0.042), float4(-0.34, 0.34, -0.17, 0.045), float4(-0.43, 0.04, 0, 0.165), float4(-0.33, 0.13, 0, 0.145), float4(-0.38, 0.30, -0.19, 0.050) };   // height, half width, bend, thickness
static const float4 BROW[7] = { float4(0.20, 0.46, 0.44, 0.48), float4(0.20, 0.46, 0.40, 0.48), float4(0.20, 0.46, 0.40, 0.46), float4(0.19, 0.44, 0.42, 0.38), float4(0.19, 0.46, 0.44, 0.40), float4(0.19, 0.44, 0.44, 0.33), float4(0.11, 0.17, 0.52, 0.40) };
static const float BROWR[7] = { -0.05, -0.05, -0.05, -0.05, -0.05, 0.036, 0.050 };
static const float3 TOP[7] = { float3(1.0, 0.66, 0.05), float3(1.0, 0.66, 0.05), float3(1.0, 0.66, 0.05), float3(1.0, 0.62, 0.045), float3(1.0, 0.58, 0.04), float3(0.90, 0.060, 0.018), float3(0.62, 0.008, 0.008) };
static const float3 LOW[7] = { float3(1.0, 0.44, 0.022), float3(1.0, 0.44, 0.022), float3(1.0, 0.44, 0.022), float3(1.0, 0.42, 0.022), float3(1.0, 0.38, 0.022), float3(0.95, 0.19, 0.02), float3(0.86, 0.10, 0.015) };
float3 face(int A, int B, float m, float2 p, float w) {
    const float3 dark = float3(0.055, 0.022, 0.006); float2 q = float2(abs(p.x), p.y), g; float T = eye.w * 0.62831853, d; int i;
    float cheek = lerp(A == 0, B == 0, m), dizzy = lerp(A == 4, B == 4, m), hot = lerp(A == 5, B == 5, m);
    float4 e = lerp(EYE[A], EYE[B], m), mo = lerp(MOUTH[A], MOUTH[B], m), br = lerp(BROW[A], BROW[B], m); float2 o = lerp(DOT[A], DOT[B], m);
    float3 c = lerp(lerp(LOW[A], LOW[B], m), lerp(TOP[A], TOP[B], m), saturate(p.y * 0.6 + 0.55)); c = lerp(c, float3(1.0, 0.16, 0.06), 0.75 * cheek * smoothstep(0.24, 0.05, length(q - float2(0.58, -0.10))));
    // white eyes with turning spirals
    c = lerp(c, float3(0.92, 0.92, 0.90), cover(length(q - e.xy) - 0.25 * dizzy, w) * saturate(dizzy * 8)); d = max(spiral(float2(q.x - e.x, p.y - e.y) * float2(p.x < 0 ? -1 : 1, 1), T * 12), length(q - e.xy) - 0.235 * dizzy); c = lerp(c, dark, cover(d, w) * saturate(dizzy * 8));
    // eyes, brows and mouth
    d = min(bend(q - e.xy, e.z, e.w, o.x, o.y), bar(q, br.xy, br.zw, lerp(BROWR[A], BROWR[B], m))); d = min(d, bend(p - float2(0, mo.x), mo.y, mo.z, mo.w, 1)); c = lerp(c, dark, cover(d, w));
    c = lerp(c, float3(0.44, 0.025, 0.017), cover(oval(p - float2(0, mo.x - 0.09), float2(0.13, 0.08) * max(dizzy, 0.05)), w) * saturate(dizzy * 8));
    // stars that circle the head
    [unroll] for (i = 0; i < 3; i++) { float a = T * 4 + i * 2.0943951; g = p - float2(cos(a) * 0.55, 0.69 + sin(a) * 0.10); g = abs(g) / max(dizzy, 0.05); float star = (pow(g.x + 1e-4, 0.6) + pow(g.y + 1e-4, 0.6) - 0.294) * 0.22, on = saturate(dizzy * 8); c = lerp(c, float3(1.0, 0.98, 0.72), cover(star, w) * on); c = lerp(c, dark, cover(abs(star) - 0.012, w) * 0.8 * on); }
    // tongue out, sweat running down
    g = p - float2(0, -0.50); d = max(bar(g, float2(0, 0.12), float2(0, 0.10 - hot * (0.20 + 0.02 * sin(T * 30))), 0.145 * hot), p.y + 0.33); c = lerp(c, float3(1.0, 0.18, 0.20), cover(d, w) * saturate(hot * 8)); c = lerp(c, float3(0.70, 0.05, 0.07), cover(bar(g, float2(0, 0.14), float2(0, 0.13 - 0.21 * hot), 0.014), w) * saturate(hot * 2 - 1));
    const float3 at[4] = { float3(-0.68, 0.34, 0.085), float3(0.66, 0.44, 0.075), float3(0.72, -0.08, 0.065), float3(-0.60, -0.24, 0.060) };
    [unroll] for (i = 0; i < 4; i++) { g = p - at[i].xy; g.y += 0.03 * sin(T * 10 + i * 2) - 0.12 * (1 - hot); c = lerp(c, lerp(float3(0.10, 0.42, 0.95), float3(0.65, 0.90, 1.0), saturate(0.5 + (g.x + g.y) * 5)), cover(drop(g, at[i].z * max(hot, 0.05)), w) * saturate(hot * 8)); }
    return c;
}
float box(float2 p, float2 h, float r) { float2 q = abs(p) - h + r; return length(max(q, 0)) + min(max(q.x, q.y), 0) - r; }
// The two chips at the front. par2.w = part: 0 the GPU, 1 the memory chip, 2 a metal leg. par2.x = 1 when there is no reading.
float4 psFace(VO i) : SV_Target {
    float3 n = normalize(i.n), v = normalize(eye.xyz - i.wp); float2 p = i.uv, q = fwidth(p); float w = clamp(length(q), 0.002, 0.25); int part = (int)par2.w;
    float3 base = part == 2 ? float3(0.75, 0.76, 0.78) : part == 1 ? float3(0.018, 0.019, 0.022) : float3(0.010, 0.085, 0.030), own = 0; float print = 0;
    if (part < 2 && dot(n, normalize(world[2].xyz)) > 0.75) {
        float2 mid, size, f; float d;
        if (!part) {                                                    // the green carrier with small parts and gold around the die
            const float3 gold = float3(0.85, 0.55, 0.14); float2 a = abs(p); bool top = p.y > a.x; if (top) a = a.yx; float2 c = float2(a.x - 0.86, frac(a.y * 6.2) - 0.5); float cap = cover(box(c * float2(1, 0.161), float2(0.048, 0.055), 0.008), w);
            if ((top ? a.y : abs(p.y)) < 0.80 && (top || a.x > a.y)) { base = lerp(base, float3(0.55, 0.40, 0.24), cap); base = lerp(base, float3(0.75, 0.75, 0.76), cap * step(0.028, abs(c.x))); }
            base = lerp(base, gold, cover(length(p - float2(-0.91, 0.91)) - 0.032, w)); base = lerp(base, gold, cover(abs(box(p, float2(0.96, 0.96), 0.03)) - 0.006, w) * 0.8);
            mid = float2(0, 0.14); size = float2(0.64, 0.62); base = lerp(base, float3(0.05, 0.05, 0.055), cover(box(p - mid, size + 0.03, 0.03), w)); f = (p - mid) / 0.80; d = box(p - mid, size, 0.03);
            print = wordT.Sample(clampS, float2(0.5 + p.x / 2.3, 0.25 - (p.y + 0.735) / 1.15)) * (p.y < -0.52);
        } else {
            mid = float2(0, 0.20); size = float2(1.06, 0.66); f = (p - mid) / 0.86; d = box(p - mid, size, 0.10);
            print = wordT.Sample(clampS, float2(0.5 + p.x / 2.6, 0.75 - (p.y + 0.69) / 1.3)) * (p.y < -0.48);
        }
        float3 c = face((int)color.x, (int)color.y, color.z, f, w / 0.8); if (par2.x > 0.5) c = dot(c, float3(0.3, 0.6, 0.1)) * float3(0.50, 0.52, 0.56);
        d = cover(d, w); base = lerp(base, c * 0.62, d); own = c * 0.36 * d; base = lerp(base, 0.80, print); own += print * 0.30;
    }
    return float4(fog(surface(i.wp, n, v, base, 0.5, i.uv * 2) + own, i.wp), 1);
}
// Fur made by math. The knot is drawn again and again in thin layers, each a bit
// further out. Every layer works out where the hairs cut through it, so the work
// grows with the number of pixels.
struct FV { float4 pos : SV_Position; float3 wp : WP; float3 n : NORMAL; float3 hair : TANGENT; float2 uv : TEXCOORD0; float h : TEXCOORD1; float clip : SV_ClipDistance0; };
FV vsFur(VI i, uint id : SV_InstanceID) {
    FV o; o.h = (par2.y + id + 1) / par2.z; float len = 0.15 * (0.4 + 0.6 * par.w), T = eye.w * 0.62831853;
    float3 n = normalize(mul(float4(i.n, 0), world).xyz); float4 w = mul(float4(i.p, 1), world);
    float3 bend = float3(0.05 * sin(T * 3 + w.y * 2.5), -0.085, 0.04 * cos(T * 4 + w.x * 2.5)); float k = o.h * o.h;
    w.xyz += n * len * o.h + bend * k; o.hair = normalize(n * len + bend * 2 * o.h);
    o.clip = 1; o.wp = w.xyz;
    o.pos = mul(w, vp); o.n = n; o.uv = i.uv; return o;
}
uint mix32(uint x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; return x ^ (x >> 16); }
float4 psFur(FV i) : SV_Target {
    // The ring counts its hairs along and around. A ball (color.w < 0) is seen as a cube with hairs on six sides.
    bool ball = color.w < 0; float3 N = normalize(i.n), an = abs(N); int side = an.x > an.y && an.x > an.z ? 0 : an.y > an.z ? 1 : 2; float2 s2 = side == 0 ? N.yz / N.x : side == 1 ? N.xz / N.y : N.xy / N.z; side = side * 2 + ((side == 0 ? N.x : side == 1 ? N.y : N.z) < 0);
    float2 many = ball ? (float2)(-color.w) * 46 : float2(760, 58); many = floor(many * (0.6 + 0.4 * par.w)); float2 uv = ball ? s2 * 0.5 + 0.5 : i.uv, q = uv * many; float fw = max(ball ? length(fwidth(i.wp)) * many.x / -color.w * 0.42 : length(fwidth(q)) * 0.6, 0.02);
    float3 wave = noiseT.SampleLevel(wrapS, ball ? s2 * 0.6 + side * 0.37 : uv * float2(26, 2), 2).xyz - 0.5; q += wave.xy * 2.6 * i.h;
    int2 c = (int2)floor(q); uint r = mix32((uint)c.x * 73856093u ^ (uint)(ball ? c.y + side * 977 : (c.y + (int)many.y) % (int)many.y) * 19349663u);
    float2 f = frac(q) - 0.5 - (float2(r & 255, (r >> 8) & 255) / 255 - 0.5) * 0.3; float len = 0.6 + 0.4 * ((r >> 16) & 255) / 255.0;
    float rad = 0.52 * sqrt(saturate(1 - i.h / len)), a = rad <= 0 ? 0 : saturate((rad - length(f)) / fw + 0.5) * saturate(rad / fw + 0.25);
    clip(a - 0.03);
    float3 e = eye.xyz; float3 v = normalize(e - i.wp), t = normalize(i.hair + wave * 0.35), sum = 0;
    float3 base = ball ? color.rgb : frac(i.uv.x * 12) > 0.5 ? float3(0.055, 0.055, 0.06) : float3(0.58, 0.66, 0.03); base *= 0.8 + 0.4 * (r >> 24) / 255.0;
    int cnt = max(1, (int)(par.x / 6));
    [loop] for (int k = 0; k < cnt; k++) {
        float g = k * 2.3999632, d = sqrt((k + 0.5) / cnt); float3 l = normalize(L + float3(cos(g), 0, sin(g)) * d * 0.12), hv = normalize(l + v);
        float tl = dot(t, l), th = dot(t, hv), s = noiseT.SampleLevel(wrapS, uv * float2(90, 7) * (1 + (k & 3)) + d, 1).x;
        float vis = shadow(i.wp + i.n * 0.04 + L * 0.05, float2(cos(g), sin(g)) * d * 0.004), wrap = saturate(dot(i.n, l) * 0.65 + 0.35);
        sum += (base * (0.75 + 0.5 * s) * sqrt(saturate(1 - tl * tl)) * wrap * 1.5 + pow(saturate(1 - th * th), 40) * 0.35 * wrap) * vis * float3(1.55, 1.45, 1.32);
    }
    float3 col = sum / cnt + base * lerp(float3(0.10, 0.10, 0.11), float3(0.24, 0.28, 0.36), i.n.y * 0.5 + 0.5) + base * (float3(1.1, 0.42, 0.06) * heat.x * (1 - camX.w) + float3(1.5, 0.12, 0.02) * camX.w) * saturate(0.35 - i.n.z * 0.65);
    return float4(fog(col * lerp(0.16, 1.15, i.h), i.wp), a);
}
// The ground between the blades, and the lawn seen from far away
float4 psFloor(VO i) : SV_Target {
    float2 P = i.wp.xz; float dry = dryAt(P); float3 sum = 0; int cnt = max(1, (int)par.x);
    float3 base = lawn(dry, 0.3) * lerp(0.35, 0.62, saturate((length(i.wp - eye.xyz) - 9) * 0.08));
    [loop] for (int k = 0; k < cnt; k++) {
        float a = k * 2.3999632, r = sqrt((k + 0.5) / cnt); float2 o = float2(cos(a), sin(a)) * r;
        float g = noiseT.SampleLevel(wrapS, P * (1 + (k & 3)) + o, 1).x + noiseT.SampleLevel(wrapS, P * 0.13 * (1 + (k & 3)) + o * 0.02, 1).y * 0.5;
        sum += base * (0.45 + 0.75 * g) * (float3(1.5, 1.4, 1.27) * L.y * shadow(i.wp, o * 0.0045) + float3(0.20, 0.24, 0.31));
    }
    return float4(fog(sum / cnt, i.wp), 1);
}
// Grass made like the fur: the ground is drawn in many thin layers, and every layer
// works out where the blades cut through it.
FV vsGrass(VI i, uint id : SV_InstanceID) {
    FV o; o.h = (par2.y + id + 1) / par2.z; o.wp = i.p; o.wp.y += 0.40 * (0.6 + 0.4 * par.w) * o.h; o.pos = mul(float4(o.wp, 1), vp); o.n = float3(0, 1, 0); o.hair = o.n; o.uv = i.p.xz; o.clip = 1; return o;
}
float4 psGrass(FV i) : SV_Target {
    float2 P = i.wp.xz; float T = eye.w * 0.62831853, h = i.h, hh = h * h; float G = floor(13 * (0.6 + 0.4 * par.w)); float2 q = P * G; float fw = max(length(fwidth(q)) * 0.45, 0.02);
    float3 low = noiseT.SampleLevel(wrapS, P * 0.11, 2).xyz; float gust = sin(T * 4 + P.x * 1.1 + P.y * 0.7 + low.x * 5) + 0.5 * sin(T * 9 + P.x * 2.3 - P.y * 1.7);
    float2 lean = (low.yz - 0.5) * 0.34 + float2(0.045, 0.02) * gust; q -= lean * hh * G;
    int2 c = (int2)floor(q); uint r = mix32((uint)c.x * 73856093u ^ (uint)c.y * 19349663u), r2 = mix32(r + 0x9e3779b9u);
    float4 R = float4(r & 255, (r >> 8) & 255, (r >> 16) & 255, r >> 24) / 255; float2 own = float2(r2 & 255, (r2 >> 8) & 255) / 255 - 0.5;
    float dry = dryAt((c + 0.5) / G), len = (0.50 + 0.50 * R.z) * (0.62 + 0.55 * low.x) * (1 - 0.14 * dry) * lerp(0.35, 1, min(smoothstep(spot.w * 0.9, spot.w * 2.2, length(P - spot.xz)), smoothstep(spotB.w * 0.7, spotB.w * 1.5, length(P - spotB.xz))));         // trampled around the chips
    float2 f = frac(q) - 0.5 - (R.xy - 0.5) * 0.34 - own * 0.62 * hh; float an = R.w * 6.2831853, cs = cos(an), sn = sin(an); f = float2(f.x * cs - f.y * sn, (f.x * sn + f.y * cs) * 1.9);
    float rad = 0.46 * pow(saturate(1 - h / len), 0.7), a = rad <= 0 ? 0 : saturate((rad - length(f)) / fw + 0.5) * saturate(rad / fw + 0.2);
    clip(a - 0.03);
    float3 v = normalize(eye.xyz - i.wp), t = normalize(float3((lean.x + own.x * 0.04) * 2 * h, 0.40, (lean.y + own.y * 0.04) * 2 * h)), sum = 0, base = lawn(saturate(dry + (own.x * 0.5) * dry), frac(R.w * 7.3)) * lerp(0.8, 1.25, h);
    int cnt = max(1, (int)(par.x / 6));
    [loop] for (int k = 0; k < cnt; k++) {
        float g = k * 2.3999632, d = sqrt((k + 0.5) / cnt); float3 l = normalize(L + float3(cos(g), 0, sin(g)) * d * 0.12), hv = normalize(l + v);
        float tl = dot(t, l), th = dot(t, hv), s = noiseT.SampleLevel(wrapS, P * 2.7 * (1 + (k & 3)) + d, 1).x, vis = shadow(i.wp + L * 0.05, float2(cos(g), sin(g)) * d * 0.004);
        sum += (base * (0.75 + 0.5 * s) * (0.55 + 0.6 * sqrt(saturate(1 - tl * tl))) + pow(saturate(1 - th * th), 30) * 0.06) * vis * float3(1.55, 1.45, 1.32);
    }
    float3 col = sum / cnt + base * float3(0.24, 0.28, 0.36) + base * float3(2.6, 0.75, 0.10) * heat.w * exp(-abs(i.wp.z + 3.95) * 0.55);
    return float4(fog(col * lerp(0.22, 1.10, saturate(h * 1.5)), i.wp), a);
}
// The round logos wave behind the card. Everything outside a disc is see-through.
VO vsFlag(VI i) {
    VO o; float T = eye.w * 0.62831853; float2 p = i.p.xy; float4 w = float4(p.x, p.y, -5.6, 1);
    float drop = saturate((6.6 - p.y) / 8), a = p.x * 0.85 + p.y * 0.30 - T * 4, b = p.x * 1.7 - p.y * 0.55 - T * 7;     // held at the top edge
    w.z += (0.60 * sin(a) + 0.18 * sin(b)) * (0.15 + 0.85 * drop); float k = 0.15 + 0.85 * drop, dx = (0.51 * cos(a) + 0.306 * cos(b)) * k, dy = (0.18 * cos(a) - 0.099 * cos(b)) * k;
    o.clip = 1; o.wp = w.xyz;
    o.pos = mul(w, vp); o.n = normalize(float3(-dx, -dy, 1)); o.t = float3(1, 0, dx); o.uv = p; return o;
}
float4 psFlag(VO i) : SV_Target {
    float2 q = i.uv / float2(3.3, 3.0) + float2(0, 0.42); q.x += fmod(abs(floor(q.y)), 2) * 0.5; float2 dx = ddx(i.uv) / 2.6, dy = ddy(i.uv) / 2.6;
    float2 f = (frac(q) - 0.5) * float2(3.3, 3.0) / 2.6 + 0.5; f.y = 1 - f.y; float3 base = float3(0.40, 0.42, 0.45); float3 m = 0;
    if (all(f > 0.001) && all(f < 0.999)) m = logoT.SampleGrad(clampS, f, dx, float2(dy.x, -dy.y)).xyz;
    float w = clamp(length(float2(length(dx), length(dy))) * 90, 0.06, 0.5); m = smoothstep(0.5 - w, 0.5 + w, m);
    base = lerp(base, float3(0.012, 0.012, 0.013), m.z); base = lerp(base, float3(0.80, 0.80, 0.80), m.x); base = lerp(base, float3(0.62, 0.70, 0.012), m.y);
    float cover = saturate(max(m.z, max(m.x, m.y))); clip(q.y < 0 ? -1 : cover - 0.01);
    float3 n = normalize(i.n), v = normalize(eye.xyz - i.wp), sum = 0; int cnt = max(1, (int)par.x);
    [loop] for (int k = 0; k < cnt; k++) {
        float a = k * 2.3999632, r = sqrt((k + 0.5) / cnt); float g = noiseT.SampleLevel(wrapS, i.uv * (2.1 + (k & 3)) + float2(cos(a), sin(a)) * r * 0.01, 1).x;
        float3 l = normalize(L + float3(cos(a), 0, sin(a)) * r * 0.12); float nl = saturate(dot(n, l) * 0.8 + 0.1);
        sum += base * (0.88 + 0.24 * g) * nl * nl * float3(2.5, 2.35, 2.15) + pow(saturate(dot(n, normalize(l + v))), 24) * 0.05;
    }
    float glow = heat.w * saturate(1.25 - (i.wp.y + 1.5) / (1.5 + 7 * heat.w)); float3 tint = lerp(lerp(lerp(1, float3(0.78, 0.92, 1.12), camZ.w), float3(1.10, 0.84, 0.58), heat.x), float3(0.80, 0.42, 0.32), camX.w);
    return float4(sum / cnt * tint + base * (float3(0.20, 0.23, 0.29) * lerp(1, tint, 0.8) + float3(1.0, 0.14, 0.02) * glow), cover);
}
// Flames in front of the logos. The ray is followed through them in many small steps,
// always the same number, so the work does not depend on the temperature.
float4 psFire(VO i) : SV_Target {
    float3 e = eye.xyz; float3 d = normalize(i.wp - e); d /= max(-d.z, 0.2); int cnt = max(14, (int)(par.x * 1.25)); float t = camY.w, F = heat.w, H = 0.8 + 7.0 * F;
    float3 sum = 0; float a = 0; float j = frac(52.98 * frac(dot(i.pos.xy, float2(0.0671, 0.00584))));
    [loop] for (int k = 0; k < cnt; k++) {
        float3 p = i.wp + d * (k + j) / cnt * 1.1; float y = p.y + 1.5; float2 q = float2(p.x + p.z * 0.6, p.y) * 0.10;
        float2 w = noiseT.SampleLevel(wrapS, q * 0.9 + float2(0.3, -t * 0.25 + p.z * 0.3), 1).yz - 0.5;
        float n = noiseT.SampleLevel(wrapS, q * float2(1.5, 0.75) + w * (0.13 + 0.22 * F) + float2(p.z * 0.25, -t * 0.225), 1).x * 0.68 + noiseT.SampleLevel(wrapS, q * float2(3.8, 2.0) + w * (0.2 + 0.4 * F) + float2(-p.z * 0.4, -t * 0.55), 1).y * 0.32;
        float f = saturate((n * 2.9 - 1.05 + 0.10 * F - y / H) * 1.7); f *= smoothstep(0.0, 0.15, F);
        sum += (float3(1.35, 0.045, 0.004) * f + float3(1.5, 0.52, 0.045) * pow(f, 7)) * (1 - a) * 2.1 / cnt; a += f * (1 - a) * 2.6 / cnt;
    }
    return float4(sum, saturate(a) * 0.8);
}
float4 psSky(FO i) : SV_Target {
    float2 q = (i.uv * 2 - 1) * float2(par.y / par.z, -1); float3 d = normalize(camX.xyz * q.x * 0.45 + camY.xyz * q.y * 0.45 - camZ.xyz);
    float s = 0; int cnt = max(1, (int)par.x);
    [loop] for (int k = 0; k < cnt; k++) s += noiseT.SampleLevel(wrapS, d.xy * (0.22 + 0.11 * (k & 3)) + float2(eye.w * 0.05, 0.13 * (k & 7)), 3).x;
    return float4(skyColor(d) * (0.72 + 0.56 * s / cnt), 1);
}
float4 psBright(FO i) : SV_Target { float3 c = tex2.SampleLevel(clampS, i.uv, 0).rgb; return float4(max(c - 1.0, 0) * 0.6, 1); }
float4 psBlur(FO i) : SV_Target {
    float3 c = 0; float w = 0; [unroll] for (int k = -8; k <= 8; k++) { float g = exp(-k * k / 22.0); c += tex2.SampleLevel(clampS, i.uv + par2.yz * k, 0).rgb * g; w += g; } return float4(c / w, 1);
}
float4 psTone(FO i) : SV_Target {
    // Hot air bends the picture. Both copies of a frame bend the same way, so the check is not disturbed.
    float t = eye.w; float2 s = i.uv * float2(par.y / par.z, 1); float3 n = noiseT.SampleLevel(wrapS, s * 0.35 + float2(0, t * 0.15), 1).xyz - 0.5, m = noiseT.SampleLevel(wrapS, s * 0.9 + float2(0.4, t * 0.4), 1).xyz - 0.5;
    float2 o = float2(sin(s.y * 52 + n.x * 16 + t * 5.6548668) * 0.0024 + n.y * 0.016 + m.x * 0.006, n.z * 0.008 + m.y * 0.004) * heat.y; o *= saturate(min(min(i.uv.x, 1 - i.uv.x), min(i.uv.y, 1 - i.uv.y)) * 20);
    i.uv += o;
    float3 c = tex2.SampleLevel(clampS, i.uv, 0).rgb + tex3.SampleLevel(clampS, i.uv, 0).rgb * 0.7; float2 v = i.uv - 0.5; c *= 1 - dot(v, v) * 0.45;
    c *= lerp(lerp(lerp(1, float3(0.80, 0.96, 1.16), camZ.w), float3(1.12, 0.90, 0.66), heat.x), float3(0.86, 0.50, 0.42), camX.w); c = saturate((c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14)); return float4(pow(c, 1 / 2.2), 1);
}
float4 psShow(FO i) : SV_Target {
    float3 c = tex2.SampleLevel(clampS, i.uv, 0).rgb; float2 t = i.uv * float2(32, 18), f = frac(t);
    float e = min(min(f.x, f.y), 1 - max(f.x, f.y));                   // thick magenta with a dark line inside, clear on any background
    if (flags[min((uint)t.y, 17) * 32 + min((uint)t.x, 31)]) { if (e < 0.10) c = float3(1, 0.0, 0.85); else if (e < 0.15) c = 0; }
    return float4(c, 1);
}
float4 psLabel(FO i) : SV_Target { return float4(tex2.SampleLevel(clampS, i.uv, 0).rgb, 1); }
Texture2D<float4> A : register(t0); Texture2D<float4> B : register(t1); RWStructuredBuffer<uint> bad : register(u0);
[numthreads(8, 8, 1)] void csCompare(uint3 id : SV_DispatchThreadID) {
    uint w, h; A.GetDimensions(w, h); if (id.x >= w || id.y >= h) return;
    float3 d = abs(A.Load(int3(id.xy, 0)).rgb - B.Load(int3(id.xy, 0)).rgb);
    if (max(d.x, max(d.y, d.z)) > 3.5 / 255) InterlockedAdd(bad[(id.y * 18 / h) * 32 + id.x * 32 / w], 1);
}
