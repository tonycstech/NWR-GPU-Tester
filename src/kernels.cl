// NWR GPU Tester - OpenCL kernels for GPU load, memory test and off-screen scene.

inline uint hash1(uint x) {
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}

// ---------------------------------------------------------------- GPU load
// Every work item in a group of SEEDS items has its own seed, and each group
// repeats the same seeds. Two neighbouring groups must therefore agree bit for
// bit. The logistic map keeps the numbers chaotic, so the bits keep toggling.
#define SEEDS 1024u

inline float4 seedf(uint s) {
    uint4 h = (uint4)(hash1(s), hash1(s + 77u), hash1(s + 1931u), hash1(s + 90001u));
    return convert_float4(h >> 9) * (0.7f / 8388608.0f) + 0.15f;
}
#define LOGI(x) { float4 t_ = fma(-(x), (x), (x)); (x) = t_ * r; }

__kernel void burn_fma(__global uint* out, uint loops, __global const float4* mem, uint memMask) {
    uint gid = (uint)get_global_id(0), s = gid % SEEDS;
    float4 a = seedf(s), b = seedf(s + 1111u), c = seedf(s + 2222u), d = seedf(s + 3333u);
    float4 e = seedf(s + 4444u), f = seedf(s + 5555u), g = seedf(s + 6666u), h = seedf(s + 7777u);
    const float4 r = (float4)(3.91f, 3.87f, 3.93f, 3.89f);
    for (uint i = 0; i < loops; i++) {
        LOGI(a) LOGI(b) LOGI(c) LOGI(d) LOGI(e) LOGI(f) LOGI(g) LOGI(h)
        LOGI(a) LOGI(b) LOGI(c) LOGI(d) LOGI(e) LOGI(f) LOGI(g) LOGI(h)
    }
    uint4 z = as_uint4(a) ^ as_uint4(b) ^ as_uint4(c) ^ as_uint4(d) ^ as_uint4(e) ^ as_uint4(f) ^ as_uint4(g) ^ as_uint4(h);
    out[gid] = z.x ^ hash1(z.y) ^ hash1(z.z + 5u) ^ hash1(z.w + 9u);
}

__kernel void burn_int(__global uint* out, uint loops, __global const float4* mem, uint memMask) {
    uint gid = (uint)get_global_id(0), s = gid % SEEDS;
    float4 a = seedf(s), b = seedf(s + 1111u), c = seedf(s + 2222u), d = seedf(s + 3333u);
    float4 e = seedf(s + 4444u), f = seedf(s + 5555u);
    uint4 u = (uint4)(s, s + 3u, s + 7u, s + 11u) * 2654435761u, v = u ^ 0x9e3779b9u;
    const float4 r = (float4)(3.91f, 3.87f, 3.93f, 3.89f);
    for (uint i = 0; i < loops; i++) {
        LOGI(a) LOGI(b) u = u * 1664525u + 1013904223u;
        LOGI(c) LOGI(d) v ^= v << 13; v ^= v >> 17; v ^= v << 5;
        LOGI(e) LOGI(f) u ^= v.yzwx;
        LOGI(a) LOGI(b) v = v * 22695477u + u;
        LOGI(c) LOGI(d) LOGI(e) LOGI(f)
    }
    uint4 z = as_uint4(a) ^ as_uint4(b) ^ as_uint4(c) ^ as_uint4(d) ^ as_uint4(e) ^ as_uint4(f) ^ u ^ v;
    out[gid] = z.x ^ hash1(z.y) ^ hash1(z.z + 5u) ^ hash1(z.w + 9u);
}

// mem holds 4096 float4 values repeated over the whole buffer. Each item reads a
// different block, so the data comes from the chips and not from the cache, while
// the values, and so the results, stay the same for equal seeds.
__kernel void burn_mix(__global uint* out, uint loops, __global const float4* mem, uint memMask) {
    uint gid = (uint)get_global_id(0), s = gid % SEEDS;
    float4 a = seedf(s), b = seedf(s + 1111u), c = seedf(s + 2222u), d = seedf(s + 3333u);
    float4 e = seedf(s + 4444u), f = seedf(s + 5555u);
    uint4 u = (uint4)(s, s + 3u, s + 7u, s + 11u) * 2654435761u;
    const float4 r = (float4)(3.91f, 3.87f, 3.93f, 3.89f);
    uint block = hash1(gid), pos = hash1(s);
    for (uint i = 0; i < loops; i++) {
        float4 m = mem[((block & memMask) << 12) + (pos & 4095u)];
        block = block * 1664525u + 1013904223u; pos += 1u;
        LOGI(a) LOGI(b) LOGI(c) LOGI(d) LOGI(e) LOGI(f)
        u = u * 1664525u + as_uint4(m);
        LOGI(a) LOGI(b) LOGI(c) LOGI(d) LOGI(e) LOGI(f)
        a = fma(a, (float4)(0.5f), m * 0.5f);
    }
    uint4 z = as_uint4(a) ^ as_uint4(b) ^ as_uint4(c) ^ as_uint4(d) ^ as_uint4(e) ^ as_uint4(f) ^ u;
    out[gid] = z.x ^ hash1(z.y) ^ hash1(z.z + 5u) ^ hash1(z.w + 9u);
}

// Hashing: ChaCha style rounds and multiplies between reads from random places in
// a large table. The next place depends on the hash so far, like memory-hard hashes.
#define QR(a, b, c, d) { a += b; d = rotate(d ^ a, 16u); c += d; b = rotate(b ^ c, 12u); a += b; d = rotate(d ^ a, 8u); c += d; b = rotate(b ^ c, 7u); }
__kernel void burn_hash(__global uint* out, uint loops, __global const float4* mem, uint memMask) {
    uint gid = (uint)get_global_id(0), s = gid % SEEDS;
    uint4 a = (uint4)(0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u) ^ s, b = (uint4)(s, s + 3u, s + 7u, s + 11u) * 2654435761u, c = b ^ 0x9e3779b9u, d = c * 1664525u + 1013904223u;
    uint block = hash1(gid);
    for (uint i = 0; i < loops; i++) {
        __global const float4* p = mem + ((block & memMask) << 12) + (a.x & 4092u);
        block = block * 1664525u + 1013904223u;
        a = (a * 16777619u) ^ as_uint4(p[0]); b = (b * 16777619u) ^ as_uint4(p[1]); c = (c * 16777619u) ^ as_uint4(p[2]); d = (d * 16777619u) ^ as_uint4(p[3]);
        for (int k = 0; k < 4; k++) { QR(a, b, c, d) b = b.yzwx; c = c.zwxy; d = d.wxyz; QR(a, b, c, d) b = b.wxyz; c = c.zwxy; d = d.yzwx; }
    }
    uint4 z = a ^ b ^ c ^ d;
    out[gid] = z.x ^ hash1(z.y) ^ hash1(z.z + 5u) ^ hash1(z.w + 9u);
}

// Memory bandwidth: long reads with almost no math.
__kernel void burn_band(__global uint* out, uint loops, __global const float4* mem, uint memMask) {
    uint gid = (uint)get_global_id(0), s = gid % SEEDS;
    uint4 u = (uint4)(s, s + 3u, s + 7u, s + 11u); uint block = hash1(gid), pos = hash1(s);
    for (uint i = 0; i < loops; i++) {
        __global const float4* p = mem + ((block & memMask) << 12) + (pos & 4080u);
        block = block * 1664525u + 1013904223u; pos += 16u;
        u = rotate(u, 5u) + (as_uint4(p[0]) ^ as_uint4(p[2]) ^ as_uint4(p[4]) ^ as_uint4(p[6]) ^ as_uint4(p[8]) ^ as_uint4(p[10]) ^ as_uint4(p[12]) ^ as_uint4(p[14]));
        u ^= as_uint4(p[1]) + as_uint4(p[3]) + as_uint4(p[5]) + as_uint4(p[7]) + as_uint4(p[9]) + as_uint4(p[11]) + as_uint4(p[13]) + as_uint4(p[15]);
    }
    out[gid] = u.x ^ hash1(u.y) ^ hash1(u.z + 5u) ^ hash1(u.w + 9u);
}

__kernel void burn_fill(__global float4* mem) {
    uint i = (uint)get_global_id(0) & 4095u;
    mem[get_global_id(0)] = seedf(i + 50000u);
}

// Counts results that differ from the neighbouring group.
__kernel void burn_check(__global const uint* out, __global uint* err) {
    uint i = (uint)get_global_id(0);
    if (out[i] != out[i ^ SEEDS]) atomic_inc(err);
}

// ------------------------------------------------------------- memory test
// mode 0 solid, 1 checkerboard, 2 walking bit, 3 address, 4 random
inline uint4 pattern(uint i, uint base, uint mode, uint seed) {
    uint4 k = (uint4)(i * 4u, i * 4u + 1u, i * 4u + 2u, i * 4u + 3u);
    switch (mode) {
    case 0: return (uint4)(seed);
    case 1: return ((k & 1u) * 0xffffffffu) ^ 0x55555555u ^ seed;
    case 2: return (uint4)(1u) << ((k + seed) & 31u);
    case 3: return k ^ (uint4)(base * 0x01000193u) ^ seed;
    default: {
        uint4 x = k * 2654435761u + base * 40503u + seed;
        x ^= x >> 15; x *= 0x85ebca77u; x ^= x >> 13; x *= 0xc2b2ae3du; x ^= x >> 16;
        return x;
    } }
}

inline void report(__global uint* err, uint i, uint4 diff, uint4 got) {
    uint4 bad = -(as_uint4(diff != 0u));
    if (atomic_add(err, bad.x + bad.y + bad.z + bad.w) == 0u) {
        err[1] = i; err[2] = diff.x | diff.y | diff.z | diff.w; err[3] = got.x;
    }
}

__kernel void mem_write(__global uint4* m, uint base, uint mode, uint seed, uint flip) {
    uint i = (uint)get_global_id(0);
    m[i] = pattern(i, base, mode, seed) ^ flip;
}

// Checks the pattern and writes its inverse in the same step.
__kernel void mem_move(__global uint4* m, uint base, uint mode, uint seed, uint flip, __global uint* err) {
    uint i = (uint)get_global_id(0);
    uint4 want = pattern(i, base, mode, seed) ^ flip, got = m[i], diff = got ^ want;
    m[i] = ~want;
    if (any(diff != 0u)) report(err, i, diff, got);
}

__kernel void mem_check(__global const uint4* m, uint base, uint mode, uint seed, uint flip, __global uint* err) {
    uint i = (uint)get_global_id(0);
    uint4 got = m[i], diff = got ^ (pattern(i, base, mode, seed) ^ flip);
    if (any(diff != 0u)) report(err, i, diff, got);
}

// ------------------------------------------------------- off-screen 3D scene
inline float knotDist(float3 p, float t) {
    float c1 = cos(t * 0.6283185f), s1 = sin(t * 0.6283185f);
    p = (float3)(c1 * p.x - s1 * p.z, p.y, s1 * p.x + c1 * p.z);
    float rr = length(p.xy), a = atan2(p.y, p.x), best = 1e9f;
    for (int k = 0; k < 2; k++) {
        float b = 1.5f * (a + 6.2831853f * k);
        float2 q = (float2)(rr - 1.15f - 0.42f * cos(b), p.z - 0.42f * sin(b));
        best = fmin(best, length(q));
    }
    return (best - 0.19f) * 0.6f;
}
inline float mapScene(float3 p, float t, int* mat) {
    float d = p.y + 1.5f; *mat = 0;
    float k = knotDist(p, t); if (k < d) { d = k; *mat = 1; }
    for (int i = 0; i < 4; i++) {
        float a = t * 0.6283185f + 1.5707963f * i, r = 0.32f + 0.1f * i;
        float3 c = (float3)(2.3f * cos(a), -1.5f + r, 2.3f * sin(a));
        float s = length(p - c) - r; if (s < d) { d = s; *mat = 2 + i; }
    }
    return d;
}
inline float3 sceneNormal(float3 p, float t) {
    int m; float2 e = (float2)(0.0015f, 0.0f);
    return normalize((float3)(mapScene(p + e.xyy, t, &m) - mapScene(p - e.xyy, t, &m),
                              mapScene(p + e.yxy, t, &m) - mapScene(p - e.yxy, t, &m),
                              mapScene(p + e.yyx, t, &m) - mapScene(p - e.yyx, t, &m)));
}
__kernel void scene_render(__global uint* img, int w, int h, float t, int iters) {
    int x = (int)get_global_id(0), y = (int)get_global_id(1);
    float2 uv = ((float2)(x + 0.5f, h - y - 0.5f) * 2.0f - (float2)(w, h)) / (float)h;
    float3 ro = (float3)(0.0f, 0.2f, 5.2f), rd = normalize((float3)(uv.x * 0.55f, uv.y * 0.55f - 0.06f, -1.0f));
    const float3 L = normalize((float3)(0.5f, 0.9f, 0.6f));
    float3 col = (float3)(0.0f); float weight = 1.0f;
    for (int bounce = 0; bounce < 3; bounce++) {
        float dist = 0.02f; int m = -1;
        for (int i = 0; i < 110; i++) {
            float d = mapScene(ro + rd * dist, t, &m);
            if (d < 0.0008f * dist) break;
            dist += d; if (dist > 30.0f) { m = -1; break; }
        }
        float3 sky = mix((float3)(0.42f, 0.47f, 0.55f), (float3)(0.30f, 0.36f, 0.45f), clamp(rd.y * 2.0f, 0.0f, 1.0f));
        if (m < 0) { col += sky * weight; break; }
        float3 p = ro + rd * dist, n = sceneNormal(p, t), base; float refl = 0.3f;
        if (m == 0) { int c = ((int)floor(p.x * 1.4f) + (int)floor(p.z * 1.4f)) & 1; base = c ? (float3)(0.55f) : (float3)(0.13f); }
        else if (m == 1) base = (float3)(0.80f, 0.55f, 0.27f);
        else if (m == 2) base = (float3)(0.62f, 0.25f, 0.62f);
        else if (m == 3) base = (float3)(0.75f, 0.70f, 0.40f);
        else if (m == 4) base = (float3)(0.75f, 0.75f, 0.76f);
        else base = (float3)(0.25f, 0.50f, 0.80f);
        float lit = 0.0f; int n2;
        for (int k = 0; k < iters; k++) {   // soft shadow from an area light
            float a = 2.3999632f * k, q = 0.12f * sqrt((k + 0.5f) / iters);
            float3 l = normalize(L + (float3)(cos(a) * q, 0.0f, sin(a) * q)); float sd = 0.03f, vis = 1.0f;
            for (int i = 0; i < 24; i++) { float d = mapScene(p + n * 0.01f + l * sd, t, &n2); if (d < 0.001f) { vis = 0.0f; break; } sd += d; if (sd > 6.0f) break; }
            lit += vis;
        }
        lit /= iters;
        float3 hv = normalize(L - rd);
        float3 c = base * (0.25f + 0.9f * lit * fmax(dot(n, L), 0.0f)) + 0.5f * lit * pown(fmax(dot(n, hv), 0.0f), 60);
        col += mix(c, sky, 1.0f - exp(-dist * 0.03f)) * weight * (1.0f - refl);
        weight *= refl; ro = p + n * 0.01f; rd = rd - 2.0f * dot(rd, n) * n;
    }
    uint3 o = convert_uint3(clamp(sqrt(col), 0.0f, 1.0f) * 255.0f + 0.5f);
    img[y * w + x] = o.z | (o.y << 8) | (o.x << 16) | 0xff000000u;
}
__kernel void scene_compare(__global const uint* a, __global const uint* b, int w, int h, __global uint* tiles) {
    int x = (int)get_global_id(0), y = (int)get_global_id(1), i = y * w + x;
    if (a[i] != b[i]) atomic_inc(&tiles[(y * 18 / h) * 32 + x * 32 / w]);
}

#ifdef cl_khr_fp64
#pragma OPENCL EXTENSION cl_khr_fp64 : enable
#define LOGD(x) { double2 t_ = fma(-(x), (x), (x)); (x) = t_ * rd; }
__kernel void burn_dbl(__global uint* out, uint loops, __global const float4* mem, uint memMask) {
    uint gid = (uint)get_global_id(0), s = gid % SEEDS;
    double2 a = convert_double2(seedf(s).xy), b = convert_double2(seedf(s + 1111u).xy), c = convert_double2(seedf(s + 2222u).xy), d = convert_double2(seedf(s + 3333u).xy);
    double2 e = convert_double2(seedf(s + 4444u).xy), f = convert_double2(seedf(s + 5555u).xy), g = convert_double2(seedf(s + 6666u).xy), h = convert_double2(seedf(s + 7777u).xy);
    const double2 rd = (double2)(3.91, 3.87);
    for (uint i = 0; i < loops; i++) {
        LOGD(a) LOGD(b) LOGD(c) LOGD(d) LOGD(e) LOGD(f) LOGD(g) LOGD(h)
        LOGD(a) LOGD(b) LOGD(c) LOGD(d) LOGD(e) LOGD(f) LOGD(g) LOGD(h)
    }
    uint4 z = as_uint4(a) ^ as_uint4(b) ^ as_uint4(c) ^ as_uint4(d) ^ as_uint4(e) ^ as_uint4(f) ^ as_uint4(g) ^ as_uint4(h);
    out[gid] = z.x ^ hash1(z.y) ^ hash1(z.z + 5u) ^ hash1(z.w + 9u);
}
#endif
