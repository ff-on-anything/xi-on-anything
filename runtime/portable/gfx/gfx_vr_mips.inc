/*
 * BC-compressed (DXT1/DXT2/DXT3) and 32-bit BGRA8 alpha-weighted auto-mipmap
 * generation for Steam Frame VR. Ported from our XIris VR patch to eliminate
 * foliage/tree fizzle on FFXI's 1-level textures while keeping memory and
 * Turnip/Adreno 750 texture bandwidth small.
 *
 * Plain ASCII only.
 */
#ifndef GFX_VR_MIPS_INC
#define GFX_VR_MIPS_INC

#include <stdint.h>
#include <string.h>

static inline void vr_mips_unpack_rgb565_bgra(uint16_t c, uint8_t out[4])
{
	const uint8_t r = (uint8_t)((c >> 11) & 31u);
	const uint8_t g = (uint8_t)((c >> 5) & 63u);
	const uint8_t b = (uint8_t)(c & 31u);
	out[0] = (uint8_t)((b << 3) | (b >> 2));
	out[1] = (uint8_t)((g << 2) | (g >> 4));
	out[2] = (uint8_t)((r << 3) | (r >> 2));
	out[3] = 255u;
}

static inline void vr_mips_unpack_rgb565_rgb(uint16_t c, uint8_t rgb[3])
{
	const uint32_t r = (c >> 11) & 31u;
	const uint32_t g = (c >> 5) & 63u;
	const uint32_t b = c & 31u;
	rgb[0] = (uint8_t)((r << 3) | (r >> 2));
	rgb[1] = (uint8_t)((g << 2) | (g >> 4));
	rgb[2] = (uint8_t)((b << 3) | (b >> 2));
}

static inline uint16_t vr_mips_pack_rgb565(uint32_t r, uint32_t g, uint32_t b)
{
	return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void vr_mips_decode_bc1_block(const uint8_t *blk, uint8_t *dst,
				     uint32_t stride, int has_explicit_alpha)
{
	const uint16_t c0 = (uint16_t)blk[0] | ((uint16_t)blk[1] << 8);
	const uint16_t c1 = (uint16_t)blk[2] | ((uint16_t)blk[3] << 8);
	uint8_t pal[4][4];
	uint32_t bits;
	uint32_t py, px;

	vr_mips_unpack_rgb565_bgra(c0, pal[0]);
	vr_mips_unpack_rgb565_bgra(c1, pal[1]);
	if (c0 > c1 || has_explicit_alpha) {
		for (int k = 0; k < 3; ++k) {
			pal[2][k] = (uint8_t)((2u * (uint32_t)pal[0][k] +
					       (uint32_t)pal[1][k] + 1u) /
					      3u);
			pal[3][k] = (uint8_t)(((uint32_t)pal[0][k] +
					       2u * (uint32_t)pal[1][k] + 1u) /
					      3u);
		}
		pal[2][3] = 255u;
		pal[3][3] = 255u;
	} else {
		for (int k = 0; k < 3; ++k) {
			pal[2][k] = (uint8_t)(((uint32_t)pal[0][k] +
					       (uint32_t)pal[1][k]) >>
					      1);
			pal[3][k] = 0u;
		}
		pal[2][3] = 255u;
		pal[3][3] = 0u;
	}

	bits = (uint32_t)blk[4] | ((uint32_t)blk[5] << 8) |
	       ((uint32_t)blk[6] << 16) | ((uint32_t)blk[7] << 24);
	for (py = 0; py < 4; ++py) {
		uint8_t *row = dst + (size_t)py * stride;
		for (px = 0; px < 4; ++px) {
			const uint32_t idx = (bits >> ((py * 4u + px) * 2u)) &
					     3u;
			row[px * 4 + 0] = pal[idx][0];
			row[px * 4 + 1] = pal[idx][1];
			row[px * 4 + 2] = pal[idx][2];
			row[px * 4 + 3] = pal[idx][3];
		}
	}
}

static void vr_mips_decode_dxt_to_bgra(const uint8_t *src, uint32_t w,
				       uint32_t h, int is_dxt3, uint8_t *dst)
{
	const uint32_t bx_count = (w + 3u) / 4u;
	const uint32_t by_count = (h + 3u) / 4u;
	const uint32_t blk_bytes = is_dxt3 ? 16u : 8u;
	const uint32_t stride = w * 4u;
	uint32_t by, bx, py, px;

	for (by = 0; by < by_count; ++by) {
		for (bx = 0; bx < bx_count; ++bx) {
			const uint8_t *blk =
				src + (size_t)(by * bx_count + bx) * blk_bytes;
			uint8_t tmp[4 * 4 * 4];
			if (is_dxt3) {
				vr_mips_decode_bc1_block(blk + 8, tmp, 16u, 1);
				for (py = 0; py < 4; ++py) {
					const uint16_t arow =
						(uint16_t)blk[py * 2] |
						((uint16_t)blk[py * 2 + 1]
						 << 8);
					for (px = 0; px < 4; ++px) {
						tmp[(py * 4 + px) * 4 + 3] =
							(uint8_t)(((arow >>
								    (px * 4u)) &
								   0xFu) *
								  17u);
					}
				}
			} else {
				vr_mips_decode_bc1_block(blk, tmp, 16u, 0);
			}
			for (py = 0; py < 4; ++py) {
				const uint32_t dy = by * 4u + py;
				if (dy >= h)
					break;
				for (px = 0; px < 4; ++px) {
					const uint32_t dx = bx * 4u + px;
					if (dx >= w)
						break;
					memcpy(dst + (size_t)dy * stride +
						       (size_t)dx * 4u,
					       tmp + (py * 4 + px) * 4, 4u);
				}
			}
		}
	}
}

static void vr_mips_downsample_bgra_2x2(const uint8_t *src, uint32_t sw,
					uint32_t sh, uint8_t *dst, uint32_t dw,
					uint32_t dh, int opaque,
					int alpha_weighted)
{
	uint32_t y, x;

	for (y = 0; y < dh; ++y) {
		const uint32_t sy0 = y * 2u;
		const uint32_t sy1 = (sy0 + 1u < sh) ? (sy0 + 1u) : sy0;
		for (x = 0; x < dw; ++x) {
			const uint32_t sx0 = x * 2u;
			const uint32_t sx1 = (sx0 + 1u < sw) ? (sx0 + 1u) : sx0;
			const uint8_t *p00 =
				src + ((size_t)sy0 * sw + sx0) * 4u;
			const uint8_t *p10 =
				src + ((size_t)sy0 * sw + sx1) * 4u;
			const uint8_t *p01 =
				src + ((size_t)sy1 * sw + sx0) * 4u;
			const uint8_t *p11 =
				src + ((size_t)sy1 * sw + sx1) * 4u;
			uint8_t *o = dst + ((size_t)y * dw + x) * 4u;
			if (opaque) {
				o[0] = (uint8_t)(((uint32_t)p00[0] + p10[0] +
						  p01[0] + p11[0] + 2u) >>
						 2);
				o[1] = (uint8_t)(((uint32_t)p00[1] + p10[1] +
						  p01[1] + p11[1] + 2u) >>
						 2);
				o[2] = (uint8_t)(((uint32_t)p00[2] + p10[2] +
						  p01[2] + p11[2] + 2u) >>
						 2);
				o[3] = 255u;
			} else if (!alpha_weighted) {
				for (int c = 0; c < 4; ++c) {
					o[c] = (uint8_t)(((uint32_t)p00[c] +
							  p10[c] + p01[c] +
							  p11[c] + 2u) >>
							 2);
				}
			} else {
				const uint32_t a0 = p00[3];
				const uint32_t a1 = p10[3];
				const uint32_t a2 = p01[3];
				const uint32_t a3 = p11[3];
				const uint32_t asum = a0 + a1 + a2 + a3;
				o[3] = (uint8_t)((asum + 2u) >> 2);
				if (asum > 0u) {
					const uint32_t half = asum >> 1;
					o[0] = (uint8_t)((p00[0] * a0 +
							  p10[0] * a1 +
							  p01[0] * a2 +
							  p11[0] * a3 + half) /
							 asum);
					o[1] = (uint8_t)((p00[1] * a0 +
							  p10[1] * a1 +
							  p01[1] * a2 +
							  p11[1] * a3 + half) /
							 asum);
					o[2] = (uint8_t)((p00[2] * a0 +
							  p10[2] * a1 +
							  p01[2] * a2 +
							  p11[2] * a3 + half) /
							 asum);
				} else {
					o[0] = (uint8_t)(((uint32_t)p00[0] +
							  p10[0] + p01[0] +
							  p11[0] + 2u) >>
							 2);
					o[1] = (uint8_t)(((uint32_t)p00[1] +
							  p10[1] + p01[1] +
							  p11[1] + 2u) >>
							 2);
					o[2] = (uint8_t)(((uint32_t)p00[2] +
							  p10[2] + p01[2] +
							  p11[2] + 2u) >>
							 2);
				}
			}
		}
	}
}

static void vr_mips_encode_bc1_block(const uint8_t block_bgra[16][4],
				     uint8_t out[8], int allow_punchthrough)
{
	int has_transparent = 0;
	uint32_t min_r = 255u, min_g = 255u, min_b = 255u;
	uint32_t max_r = 0u, max_g = 0u, max_b = 0u;
	uint32_t active = 0u;
	const uint32_t alpha_skip = allow_punchthrough ? 128u : 16u;
	uint32_t ins_r, ins_g, ins_b;
	uint16_t c0, c1;
	uint32_t bits = 0u;
	int i;

	for (i = 0; i < 16; ++i) {
		uint32_t b, g, r;
		if (block_bgra[i][3] < alpha_skip) {
			if (allow_punchthrough)
				has_transparent = 1;
			continue;
		}
		b = block_bgra[i][0];
		g = block_bgra[i][1];
		r = block_bgra[i][2];
		if (r < min_r)
			min_r = r;
		if (g < min_g)
			min_g = g;
		if (b < min_b)
			min_b = b;
		if (r > max_r)
			max_r = r;
		if (g > max_g)
			max_g = g;
		if (b > max_b)
			max_b = b;
		++active;
	}
	if (active == 0u) {
		if (allow_punchthrough) {
			out[0] = out[1] = out[2] = out[3] = 0u;
			out[4] = out[5] = out[6] = out[7] = 0xFFu;
			return;
		}
		for (i = 0; i < 16; ++i) {
			const uint32_t b = block_bgra[i][0];
			const uint32_t g = block_bgra[i][1];
			const uint32_t r = block_bgra[i][2];
			if (r < min_r)
				min_r = r;
			if (g < min_g)
				min_g = g;
			if (b < min_b)
				min_b = b;
			if (r > max_r)
				max_r = r;
			if (g > max_g)
				max_g = g;
			if (b > max_b)
				max_b = b;
		}
	}

	ins_r = (max_r - min_r) >> 4;
	ins_g = (max_g - min_g) >> 4;
	ins_b = (max_b - min_b) >> 4;
	if (min_r + ins_r <= max_r)
		min_r += ins_r;
	if (min_g + ins_g <= max_g)
		min_g += ins_g;
	if (min_b + ins_b <= max_b)
		min_b += ins_b;
	if (max_r >= min_r + ins_r)
		max_r -= ins_r;
	if (max_g >= min_g + ins_g)
		max_g -= ins_g;
	if (max_b >= min_b + ins_b)
		max_b -= ins_b;

	c0 = vr_mips_pack_rgb565(max_r, max_g, max_b);
	c1 = vr_mips_pack_rgb565(min_r, min_g, min_b);

	if (has_transparent) {
		uint8_t pal[3][3];
		if (c0 > c1) {
			uint16_t t = c0;
			c0 = c1;
			c1 = t;
		}
		vr_mips_unpack_rgb565_rgb(c0, pal[0]);
		vr_mips_unpack_rgb565_rgb(c1, pal[1]);
		for (int k = 0; k < 3; ++k)
			pal[2][k] = (uint8_t)(((uint32_t)pal[0][k] +
					       (uint32_t)pal[1][k]) >>
					      1);
		for (i = 0; i < 16; ++i) {
			uint32_t idx = 3u;
			if (block_bgra[i][3] >= 128u) {
				const int r = (int)block_bgra[i][2];
				const int g = (int)block_bgra[i][1];
				const int b = (int)block_bgra[i][0];
				int best_d = 0x7fffffff;
				for (uint32_t p = 0; p < 3u; ++p) {
					const int dr = r - (int)pal[p][0];
					const int dg = g - (int)pal[p][1];
					const int db = b - (int)pal[p][2];
					const int d =
						dr * dr + dg * dg + db * db;
					if (d < best_d) {
						best_d = d;
						idx = p;
					}
				}
			}
			bits |= idx << (uint32_t)(i * 2);
		}
	} else if (c0 != c1) {
		uint8_t pal[4][3];
		if (c0 < c1) {
			uint16_t t = c0;
			c0 = c1;
			c1 = t;
		}
		vr_mips_unpack_rgb565_rgb(c0, pal[0]);
		vr_mips_unpack_rgb565_rgb(c1, pal[1]);
		for (int k = 0; k < 3; ++k) {
			pal[2][k] = (uint8_t)((2u * (uint32_t)pal[0][k] +
					       (uint32_t)pal[1][k] + 1u) /
					      3u);
			pal[3][k] = (uint8_t)(((uint32_t)pal[0][k] +
					       2u * (uint32_t)pal[1][k] + 1u) /
					      3u);
		}
		for (i = 0; i < 16; ++i) {
			const int r = (int)block_bgra[i][2];
			const int g = (int)block_bgra[i][1];
			const int b = (int)block_bgra[i][0];
			int best_d = 0x7fffffff;
			uint32_t idx = 0u;
			for (uint32_t p = 0; p < 4u; ++p) {
				const int dr = r - (int)pal[p][0];
				const int dg = g - (int)pal[p][1];
				const int db = b - (int)pal[p][2];
				const int d = dr * dr + dg * dg + db * db;
				if (d < best_d) {
					best_d = d;
					idx = p;
				}
			}
			bits |= idx << (uint32_t)(i * 2);
		}
	}

	out[0] = (uint8_t)(c0 & 0xFFu);
	out[1] = (uint8_t)(c0 >> 8);
	out[2] = (uint8_t)(c1 & 0xFFu);
	out[3] = (uint8_t)(c1 >> 8);
	out[4] = (uint8_t)(bits & 0xFFu);
	out[5] = (uint8_t)((bits >> 8) & 0xFFu);
	out[6] = (uint8_t)((bits >> 16) & 0xFFu);
	out[7] = (uint8_t)((bits >> 24) & 0xFFu);
}

static void vr_mips_encode_bgra_to_dxt(const uint8_t *bgra, uint32_t w,
				       uint32_t h, int is_dxt3, uint8_t *out)
{
	const uint32_t bx_count = (w + 3u) / 4u;
	const uint32_t by_count = (h + 3u) / 4u;
	const uint32_t blk_bytes = is_dxt3 ? 16u : 8u;
	uint32_t by, bx, py, px;

	for (by = 0; by < by_count; ++by) {
		for (bx = 0; bx < bx_count; ++bx) {
			uint8_t block[16][4];
			uint8_t *dst;
			for (py = 0; py < 4u; ++py) {
				const uint32_t sy = (by * 4u + py < h) ?
							    (by * 4u + py) :
							    (h - 1u);
				for (px = 0; px < 4u; ++px) {
					const uint32_t sx =
						(bx * 4u + px < w) ?
							(bx * 4u + px) :
							(w - 1u);
					const uint8_t *p =
						bgra +
						((size_t)sy * w + sx) * 4u;
					uint8_t *dp = block[py * 4u + px];
					dp[0] = p[0];
					dp[1] = p[1];
					dp[2] = p[2];
					dp[3] = p[3];
				}
			}
			dst = out + (size_t)(by * bx_count + bx) * blk_bytes;
			if (is_dxt3) {
				for (py = 0; py < 4u; ++py) {
					uint16_t arow = 0u;
					for (px = 0; px < 4u; ++px) {
						uint32_t a =
							block[py * 4u + px][3];
						const uint16_t a4 =
							(uint16_t)((a * 15u +
								    127u) /
								   255u);

						arow |= (uint16_t)(a4 << (px *
									  4u));
					}
					dst[py * 2u + 0u] =
						(uint8_t)(arow & 0xFFu);
					dst[py * 2u + 1u] =
						(uint8_t)(arow >> 8);
				}
				vr_mips_encode_bc1_block(block, dst + 8, 0);
			} else {
				vr_mips_encode_bc1_block(block, dst, 1);
			}
		}
	}
}

#endif
