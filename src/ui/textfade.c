#include "src/ui/textfade.h"

#include <math.h>

#include "src/ui/nighttint.h"

static float to_linear(float c) {
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static float from_linear(float c) {
	if (c <= 0) return 0;
	if (c >= 1) return 1;
	return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1 / 2.4f) - 0.055f;
}

static void to_oklab(uint32_t rgb, float lab[3]) {
	float r = to_linear((rgb >> 16 & 255) / 255.0f), g = to_linear((rgb >> 8 & 255) / 255.0f), b = to_linear((rgb & 255) / 255.0f);
	float l = cbrtf(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
	float m = cbrtf(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
	float s = cbrtf(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
	lab[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
	lab[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
	lab[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}

static void from_oklab(const float lab[3], float rgb[3]) {
	float l = lab[0] + 0.3963377774f * lab[1] + 0.2158037573f * lab[2];
	float m = lab[0] - 0.1055613458f * lab[1] - 0.0638541728f * lab[2];
	float s = lab[0] - 0.0894841775f * lab[1] - 1.2914855480f * lab[2];
	l *= l * l, m *= m * m, s *= s * s;
	rgb[0] = from_linear(4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s);
	rgb[1] = from_linear(-1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s);
	rgb[2] = from_linear(-0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s);
}

void textfade_build(uint32_t top, uint32_t foot, int32_t h, uint16_t *px) {
	static const float at[2][2] = {{0.125f, 0.625f}, {0.875f, 0.375f}}; /* a level is rounded up from here */
	static const float top_level[3] = {31, 63, 31};
	float a[3], b[3], turn, chroma[2], hue;
	uint32_t scale[3];
	to_oklab(top, a);
	to_oklab(foot, b);
	nighttint_scales(scale);
	chroma[0] = hypotf(a[1], a[2]), chroma[1] = hypotf(b[1], b[2]);
	hue = atan2f(a[2], a[1]);
	turn = atan2f(b[2], b[1]) - hue; /* the shorter way round */
	if (turn > (float)M_PI) turn -= 2 * (float)M_PI;
	if (turn < -(float)M_PI) turn += 2 * (float)M_PI;
	for (int32_t y = 0; y < h; y++) {
		float t = h > 1 ? (float)y / (float)(h - 1) : 0, lab[3], rgb[3];
		for (int k = 0; k < 3; k++) lab[k] = a[k] + (b[k] - a[k]) * t;
		float c = chroma[0] + (chroma[1] - chroma[0]) * t, to = hue + turn * t;
		lab[1] = (lab[1] + c * cosf(to)) / 2;
		lab[2] = (lab[2] + c * sinf(to)) / 2;
		from_oklab(lab, rgb);
		for (int x = 0; x < 2; x++) {
			uint32_t c[3];
			for (int k = 0; k < 3; k++) c[k] = (uint32_t)(rgb[k] * (float)scale[k] / 4096 * top_level[k] + 0.999f - at[y & 1][x] * 0.998f);
			*px++ = (uint16_t)(c[0] << 11 | c[1] << 5 | c[2]);
		}
	}
}
