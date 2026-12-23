// How the artifact removal writes a plane: as it is at 16 bits, or dithered to quantStep with FFmpeg's
// 8 x 8 ordered pattern, for the video processor's own planes, which keep 8 or 10 bits. VEC and
// quantStep are the including shader's.

static const uint kDither[64] = {
	 0, 48, 12, 60,  3, 51, 15, 63,
	32, 16, 44, 28, 35, 19, 47, 31,
	 8, 56,  4, 52, 11, 59,  7, 55,
	40, 24, 36, 20, 43, 27, 39, 23,
	 2, 50, 14, 62,  1, 49, 13, 61,
	34, 18, 46, 30, 33, 17, 45, 29,
	10, 58,  6, 54,  9, 57,  5, 53,
	42, 26, 38, 22, 41, 25, 37, 21,
};

VEC Store(VEC v, uint2 p)
{
	if (quantStep > 0) {
		const float d = (kDither[(p.y & 7) * 8 + (p.x & 7)] + 0.5) / 64.0;
		v = floor(v / quantStep + d) * quantStep;
	}
	return saturate(v);
}
