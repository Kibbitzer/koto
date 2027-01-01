#include "src/ui/aaline.h"

#include <math.h>

#define PIECE_PX 2.0f /* the curve is drawn in straight pieces about this long across */

static float clampf(float v, float lo, float hi) {
	return v < lo ? lo : v > hi ? hi : v;
}

/* The curve at place t (in steps from the first point): a cubic through the points (Catmull-Rom), level past the ends. */
static float curve_at(const float *y, int n, float t) {
	t = clampf(t, 0, (float)(n - 1));
	int i = (int)t;
	if (i > n - 2) i = n - 2;
	float u = t - (float)i, b = y[i], c = y[i + 1], a = i ? y[i - 1] : b, d = i + 2 < n ? y[i + 2] : c;
	return b + 0.5f * u * (c - a + u * (2 * a - 5 * b + 4 * c - d + u * (3 * (b - c) + d - a)));
}

/* A straight piece with round ends, r the half of its width. */
static void piece(aaline_mask_t *m, float ax, float ay, float bx, float by, float r) {
	float reach = r + 0.5f, dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
	int x1 = (int)ceilf(clampf(fminf(ax, bx) - reach, 0, (float)m->w)), x2 = (int)floorf(clampf(fmaxf(ax, bx) + reach, -1, (float)(m->w - 1)));
	int y1 = (int)ceilf(clampf(fminf(ay, by) - reach, 0, (float)m->h)), y2 = (int)floorf(clampf(fmaxf(ay, by) + reach, -1, (float)(m->h - 1)));
	float reach2 = reach * reach, full = reach > 1 ? (reach - 1) * (reach - 1) : 0, ux = len2 > 0 ? dx / len2 : 0, uy = len2 > 0 ? dy / len2 : 0;
	for (int y = y1; y <= y2; y++) {
		uint8_t *row = m->px + y * m->stride;
		float px = (float)x1 - ax, py = (float)y - ay, k = px * ux + py * uy; /* k: how far along the piece the pixel is */
		for (int x = x1; x <= x2; x++, px += 1, k += ux) {
			if (row[x] == 255) continue;
			float on = k < 0 ? 0 : k > 1 ? 1 : k, ex = px - on * dx, ey = py - on * dy, d2 = ex * ex + ey * ey;
			if (d2 >= reach2) continue;
			uint8_t a = d2 <= full ? 255 : (uint8_t)((reach - sqrtf(d2)) * 255 + 0.5f);
			if (a > row[x]) row[x] = a;
		}
	}
}

void aaline_curve(aaline_mask_t *m, const float *y, int n, float x0, float x1, float width) {
	int pieces = (int)ceilf((x1 - x0) / PIECE_PX);
	if (pieces < 1) pieces = 1;
	float px = x0, py = y[0];
	for (int i = 1; i <= pieces; i++) {
		float f = (float)i / (float)pieces, qx = x0 + f * (x1 - x0), qy = curve_at(y, n, f * (float)(n - 1));
		piece(m, px, py, qx, qy, width / 2);
		px = qx;
		py = qy;
	}
}

void aaline_fill(aaline_mask_t *m, const float *y, int n, float x0, float x1, float zero, uint8_t opa) {
	int from = (int)ceilf(clampf(x0, 0, (float)m->w)), to = (int)floorf(clampf(x1, -1, (float)(m->w - 1)));
	for (int x = from; x <= to; x++) {
		float v = curve_at(y, n, ((float)x - x0) / (x1 - x0) * (float)(n - 1));
		float top = clampf(fminf(v, zero), -0.5f, (float)m->h - 0.5f), foot = clampf(fmaxf(v, zero), -0.5f, (float)m->h - 0.5f);
		int first = (int)(top + 0.5f), last = (int)ceilf(foot - 0.5f); /* the rows it touches: whole ones between these two */
		if (last > m->h - 1) last = m->h - 1;
		uint8_t *p = m->px + first * m->stride + x;
		for (int r = first; r <= last; r++, p += m->stride) {
			int a = opa;
			if (r == first || r == last) a = (int)((fminf(foot, (float)r + 0.5f) - fmaxf(top, (float)r - 0.5f)) * (float)opa + 0.5f);
			if (a > 0) *p = *p ? (uint8_t)(*p + (a * (255 - *p) + 127) / 255) : (uint8_t)a;
		}
	}
}
