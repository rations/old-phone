// Photos in dim light: several pictures taken one after the other become one with less noise, and the coloured specks go.
//
// The hand moves a little between them, so each piece of a later picture is looked for near its place in the first one. What does
// not match (somebody moved) is left out there, and that spot keeps the noise of one picture.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

namespace dim {

typedef std::vector<uint8_t> Bytes;   // RGBx, without gaps

template <class Work> void share(int n, Work work) {   // work(from, to), on several processors
    const int parts = std::max(1, std::min(6, int(std::thread::hardware_concurrency())));
    std::vector<std::thread> all;
    for (int i = 0; i < parts; i++) all.emplace_back([=] { work(n * i / parts, n * (i + 1) / parts); });
    for (auto &t : all) t.join();
}

struct Grey { int w, h; std::vector<uint8_t> v; };

inline Grey grey(const Bytes &p, int w, int h) {   // half the size
    Grey g{w / 2, h / 2, std::vector<uint8_t>(size_t(w / 2) * (h / 2))};
    share(g.h, [&](int a, int b) {
        for (int y = a; y < b; y++) {
            const uint8_t *r = &p[size_t(y) * 2 * w * 4], *s = r + size_t(w) * 4;
            uint8_t *o = &g.v[size_t(y) * g.w];
            for (int x = 0; x < g.w; x++, r += 8, s += 8)
                o[x] = uint8_t((r[0] + r[4] + s[0] + s[4] + 2 * (r[1] + r[5] + s[1] + s[5]) + r[2] + r[6] + s[2] + s[6]) >> 4);
        }
    });
    return g;
}

inline Grey half(const Grey &g) {
    Grey o{g.w / 2, g.h / 2, std::vector<uint8_t>(size_t(g.w / 2) * (g.h / 2))};
    for (int y = 0; y < o.h; y++) for (int x = 0; x < o.w; x++) {
        const uint8_t *r = &g.v[size_t(y) * 2 * g.w + x * 2];
        o.v[size_t(y) * o.w + x] = uint8_t((r[0] + r[1] + r[g.w] + r[g.w + 1] + 2) >> 2);
    }
    return o;
}

// How different a piece of a (at x, y) is from b at the same place moved by dx, dy. Outside of b: very.
inline unsigned unlike(const Grey &a, const Grey &b, int x, int y, int w, int h, int dx, int dy, int step) {
    if (x + dx < 0 || y + dy < 0 || x + dx + w > b.w || y + dy + h > b.h) return 1u << 30;
    unsigned sum = 0;
    for (int j = 0; j < h; j += step) {
        const uint8_t *p = &a.v[size_t(y + j) * a.w + x], *q = &b.v[size_t(y + dy + j) * b.w + x + dx];
        for (int i = 0; i < w; i++) sum += unsigned(std::abs(int(p[i]) - int(q[i])));
    }
    return sum;
}

// Adds what fits of the other pictures to the first.
inline void merge(Bytes &first, std::vector<Bytes> &others, int w, int h) {
    const int T = 32;   // a piece: 32 x 32 at half size
    const Grey a = grey(first, w, h), a2 = half(a), a4 = half(a2);
    const int tw = (a.w + T - 1) / T, th = (a.h + T - 1) / T;
    struct Fit { int dx, dy; float weight; };   // in pixels
    std::vector<std::vector<Fit>> fits;
    for (auto &other : others) {
        const Grey b = grey(other, w, h), b4 = half(half(b));
        int gx = 0, gy = 0;
        unsigned best = ~0u;
        const int m = 14;   // the whole picture: up to 112 pixels
        for (int dy = -m; dy <= m; dy++) for (int dx = -m; dx <= m; dx++) {
            unsigned u = unlike(a4, b4, m, m, a4.w - 2 * m, a4.h - 2 * m, dx, dy, 3) + unsigned(dx * dx + dy * dy);
            if (u < best) best = u, gx = dx, gy = dy;
        }
        gx *= 4, gy *= 4;
        std::vector<Fit> f(size_t(tw) * th);
        std::vector<float> levels(f.size());
        share(th, [&](int from, int to) {
            for (int ty = from; ty < to; ty++) for (int tx = 0; tx < tw; tx++) {
                int x = std::min(tx * T, a.w - T), y = std::min(ty * T, a.h - T), bx = 0, by = 0;
                unsigned best = ~0u;
                for (int dy = gy - 5; dy <= gy + 5; dy++) for (int dx = gx - 5; dx <= gx + 5; dx++) {
                    unsigned u = unlike(a, b, x, y, T, T, dx, dy, 1);
                    u += unsigned((std::abs(dx - gx) + std::abs(dy - gy)) * 24);   // on a plain wall: like the whole picture
                    if (u < best) best = u, bx = dx, by = dy;
                }
                // Then to the pixel, in the pictures themselves.
                int fx = bx * 2, fy = by * 2;
                unsigned close = ~0u;
                for (int dy = by * 2 - 1; dy <= by * 2 + 1; dy++) for (int dx = bx * 2 - 1; dx <= bx * 2 + 1; dx++) {
                    int px = x * 2, py = y * 2;
                    if (px + dx < 0 || py + dy < 0 || px + dx + 2 * T > w || py + dy + 2 * T > h) continue;
                    unsigned sum = 0;
                    for (int j = 0; j < 2 * T; j += 2) {
                        const uint8_t *q = &first[(size_t(py + j) * w + px) * 4], *r = &other[(size_t(py + dy + j) * w + px + dx) * 4];
                        for (int i = 0; i < 2 * T; i++) sum += unsigned(std::abs(q[i * 4] + 2 * q[i * 4 + 1] + q[i * 4 + 2] - r[i * 4] - 2 * r[i * 4 + 1] - r[i * 4 + 2]));
                    }
                    if (dx != bx * 2 || dy != by * 2) sum += sum / 64;
                    if (sum < close) close = sum, fx = dx, fy = dy;
                }
                f[size_t(ty) * tw + tx] = {fx, fy, 0};
                levels[size_t(ty) * tw + tx] = best >= 1u << 30 ? 1e9f : float(best) / (T * T);
            }
        });
        // Most pieces fit, and differ by the noise alone: that tells how much noise there is.
        std::vector<float> sorted = levels;
        std::nth_element(sorted.begin(), sorted.begin() + long(sorted.size() / 2), sorted.end());
        float usual = std::max(1.f, sorted[sorted.size() / 2]);
        for (size_t i = 0; i < f.size(); i++) f[i].weight = std::clamp(2.6f - levels[i] / usual, 0.f, 1.f);
        fits.push_back(f);
    }
    Bytes out(first.size());
    share(th, [&](int from, int to) {
        std::vector<uint32_t> sum(size_t(w) * 3), count(static_cast<size_t>(w));
        for (int y = from * T * 2; y < (to == th ? h : to * T * 2); y++) {
            const uint8_t *p = &first[size_t(y) * w * 4];
            for (int x = 0; x < w; x++) sum[x * 3] = p[x * 4] * 64u, sum[x * 3 + 1] = p[x * 4 + 1] * 64u, sum[x * 3 + 2] = p[x * 4 + 2] * 64u, count[x] = 64;
            for (size_t k = 0; k < others.size(); k++) for (int tx = 0; tx < tw; tx++) {
                // The weights and shifts change smoothly at no cost worth having; the pieces are small and the shifts nearly the same.
                const Fit &f = fits[k][size_t(std::min(y / (T * 2), th - 1)) * tw + tx];
                unsigned weight = unsigned(f.weight * 64);
                int sy = y + f.dy;
                if (!weight || sy < 0 || sy >= h) continue;
                const uint8_t *q = &others[k][size_t(sy) * w * 4];
                int x0 = std::max(tx * T * 2, -f.dx), x1 = std::min(tx == tw - 1 ? w : (tx + 1) * T * 2, w - f.dx);
                for (int x = x0; x < x1; x++) {
                    const uint8_t *s = q + size_t(x + f.dx) * 4;
                    sum[x * 3] += s[0] * weight, sum[x * 3 + 1] += s[1] * weight, sum[x * 3 + 2] += s[2] * weight, count[x] += weight;
                }
            }
            uint8_t *o = &out[size_t(y) * w * 4];
            for (int x = 0; x < w; x++) for (int c = 0; c < 3; c++) o[x * 4 + c] = uint8_t((sum[x * 3 + c] + count[x] / 2) / count[x]);
        }
    });
    first.swap(out);
}

// Evens out colour (not brightness) over about 20 pixels, but not across edges.
inline void calm_colours(Bytes &p, int w, int h) {
    const int cw = w / 4, ch = h / 4, R = 2;
    std::vector<int16_t> small(size_t(cw) * ch * 3), done(small.size());   // brightness, blue, red
    share(ch, [&](int from, int to) {
        for (int y = from; y < to; y++) for (int x = 0; x < cw; x++) {
            int r = 0, g = 0, b = 0;
            for (int j = 0; j < 4; j++) {
                const uint8_t *s = &p[(size_t(y * 4 + j) * w + size_t(x) * 4) * 4];
                for (int i = 0; i < 4; i++, s += 4) r += s[0], g += s[1], b += s[2];
            }
            int l = (r + 2 * g + b) / 4;
            int16_t *o = &small[(size_t(y) * cw + x) * 3];
            o[0] = int16_t(l / 4), o[1] = int16_t(b - l), o[2] = int16_t(r - l);   // colours in 1/16
        }
    });
    int near[1024];
    for (int d = 0; d < 1024; d++) near[d] = int(64 * std::exp(-double(d * d) / (2 * 36 * 36)));   // of brightness, in 1/4
    for (int pass = 0; pass < 2; pass++) {
        const int gap = pass ? 1 : 2;
        share(ch, [&](int from, int to) {
            for (int y = from; y < to; y++) for (int x = 0; x < cw; x++) {
                const int16_t *c = &small[(size_t(y) * cw + x) * 3];
                int sb = 0, sr = 0, n = 0;
                for (int j = -R; j <= R; j++) for (int i = -R; i <= R; i++) {
                    int yy = std::clamp(y + j * gap, 0, ch - 1), xx = std::clamp(x + i * gap, 0, cw - 1);
                    const int16_t *q = &small[(size_t(yy) * cw + xx) * 3];
                    int k = near[std::min(1023, std::abs(q[0] - c[0]))] + near[std::min(1023, (std::abs(q[1] - c[1]) + std::abs(q[2] - c[2])) / 6)];
                    sb += q[1] * k, sr += q[2] * k, n += k;
                }
                int16_t *o = &done[(size_t(y) * cw + x) * 3];
                o[0] = c[0], o[1] = int16_t(sb / n), o[2] = int16_t(sr / n);
            }
        });
        small.swap(done);
    }
    share(h, [&](int from, int to) {
        for (int y = from; y < to; y++) {
            // Between four neighbours, in eighths.
            int fy = std::clamp(y * 2 - 3, 0, (ch - 1) * 8), y0 = std::min(fy / 8, ch - 2), vy = fy - y0 * 8;
            uint8_t *o = &p[size_t(y) * w * 4];
            const int16_t *a = &small[size_t(y0) * cw * 3], *b = a + cw * 3;
            for (int x = 0; x < w; x++, o += 4) {
                int fx = std::clamp(x * 2 - 3, 0, (cw - 1) * 8), x0 = std::min(fx / 8, cw - 2), vx = fx - x0 * 8, colour[3];
                for (int c = 1; c < 3; c++)
                    colour[c] = ((a[x0 * 3 + c] * (8 - vx) + a[x0 * 3 + 3 + c] * vx) * (8 - vy) + (b[x0 * 3 + c] * (8 - vx) + b[x0 * 3 + 3 + c] * vx) * vy) / 64;
                int l = (o[0] + 2 * o[1] + o[2]) * 4, blue = l + colour[1], red = l + colour[2], green = (4 * l - blue - red) / 2;
                o[0] = uint8_t(std::clamp((red + 8) >> 4, 0, 255)), o[1] = uint8_t(std::clamp((green + 8) >> 4, 0, 255)), o[2] = uint8_t(std::clamp((blue + 8) >> 4, 0, 255));
            }
        }
    });
}

}  // namespace dim
