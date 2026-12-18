/*
 * Unit tests for Phase 2 offline DAT extraction, material classification,
 * BC7/BC5 PBR synthesis, and runtime pack loading compatibility.
 */
#define _DEFAULT_SOURCE
#include "gfx_pbr_pack.h"
#include "pbr_synth.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void wr_u16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void wr_u32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint16_t pack_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* Encodes RGBA8 pixels into simple DXT3 blocks (2 endpoints per 4x4 block). */
static void encode_dxt3_simple(const uint8_t *rgba, uint32_t w, uint32_t h,
			       uint8_t *out)
{
	uint32_t bw = w / 4u;
	uint32_t bh = h / 4u;

	for (uint32_t by = 0; by < bh; ++by) {
		for (uint32_t bx = 0; bx < bw; ++bx, out += 16) {
			const uint8_t *p0 =
				rgba + ((size_t)(by * 4u) * w + bx * 4u) * 4u;
			const uint8_t *p1 = rgba + ((size_t)(by * 4u + 3u) * w +
						    (bx * 4u + 3u)) *
							   4u;
			uint16_t c0 = pack_rgb565(p0[0], p0[1], p0[2]);
			uint16_t c1 = pack_rgb565(p1[0], p1[1], p1[2]);
			uint32_t bits = 0;

			memset(out, 0, 16);
			for (int i = 0; i < 16; ++i) {
				uint32_t x = bx * 4u + (uint32_t)(i & 3);
				uint32_t y = by * 4u + (uint32_t)(i >> 2);
				const uint8_t *px =
					rgba + ((size_t)y * w + x) * 4u;
				uint8_t a4 = (uint8_t)(px[3] >> 4);
				uint32_t idx;
				int d0, d1;

				out[i / 2] |= (uint8_t)(a4 << ((i & 1) * 4));
				d0 = abs((int)px[0] - (int)p0[0]) +
				     abs((int)px[1] - (int)p0[1]) +
				     abs((int)px[2] - (int)p0[2]);
				d1 = abs((int)px[0] - (int)p1[0]) +
				     abs((int)px[1] - (int)p1[1]) +
				     abs((int)px[2] - (int)p1[2]);
				idx = d0 <= d1 ? 0u : 1u;
				bits |= idx << (2 * i);
			}
			wr_u16(out + 8, c0);
			wr_u16(out + 10, c1);
			wr_u32(out + 12, bits);
		}
	}
}

/* Appends one 16-byte aligned FFXI DAT chunk to buf and returns new offset. */
static size_t append_chunk(uint8_t *buf, size_t off, unsigned int ct,
			   const uint8_t *payload, size_t payload_sz)
{
	size_t total = (16u + payload_sz + 15u) & ~15u;
	uint32_t info = (ct & 0x7fu) | (uint32_t)((total / 16u) << 7);

	memset(buf + off, 0, total);
	memcpy(buf + off, "TEST", 4);
	wr_u32(buf + off + 4, info);
	if (payload && payload_sz)
		memcpy(buf + off + 16, payload, payload_sz);
	return off + total;
}

/* Builds one 0x20 DXT3 texture payload (57-byte hdr + 12-byte DXT hdr). */
static uint8_t *make_dxt3_payload(const char *cat, const char *name, uint32_t w,
				  uint32_t h, const uint8_t *rgba,
				  size_t *out_sz, size_t *out_dxt_off,
				  size_t *out_dxt_sz)
{
	size_t dsz = (size_t)(w / 4u) * (h / 4u) * 16u;
	size_t psz = 57u + 12u + dsz;
	uint8_t *p = (uint8_t *)calloc(1, psz);
	size_t cl, nl;

	assert(p != NULL);
	p[0] = 0xa1u;
	memset(p + 1, ' ', 16);
	cl = strlen(cat);
	nl = strlen(name);
	memcpy(p + 1, cat, cl < 8u ? cl : 8u);
	memcpy(p + 9, name, nl < 8u ? nl : 8u);
	wr_u32(p + 21, w);
	wr_u32(p + 25, h);
	wr_u16(p + 31, 32u);
	/* FFXI stores DXT FourCC reversed in the 0x20 payload. */
	p[57] = '3';
	p[58] = 'T';
	p[59] = 'X';
	p[60] = 'D';
	encode_dxt3_simple(rgba, w, h, p + 57u + 12u);
	*out_sz = psz;
	if (out_dxt_off)
		*out_dxt_off = 57u + 12u;
	if (out_dxt_sz)
		*out_dxt_sz = dsz;
	return p;
}

struct walk_rec {
	struct pbr_dat_tex items[8];
	int count;
};

static int collect_cb(struct pbr_dat_tex *tex, void *vctx)
{
	struct walk_rec *r = (struct walk_rec *)vctx;

	assert(r->count < 8);
	r->items[r->count++] = *tex;
	return 0;
}

static void fill_cobble(uint8_t *rgba, uint32_t w, uint32_t h)
{
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			float sx = sinf((float)x * 6.283185f / (float)w * 4.0f);
			float sy = sinf((float)y * 6.283185f / (float)h * 4.0f);
			int v = 128 + (int)(38.0f * sx * sy);
			uint8_t *p = rgba + ((size_t)y * w + x) * 4u;

			p[0] = (uint8_t)v;
			p[1] = (uint8_t)(v - 4);
			p[2] = (uint8_t)(v - 8);
			/* Mimic FFXI opaque floor: 94% a=0, 6% a=0x88 mask. */
			p[3] = ((x + y) % 16u == 0u) ? 0x88u : 0u;
		}
	}
}

static void fill_trim_door(uint8_t *rgba, uint32_t w, uint32_t h)
{
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			uint8_t *p = rgba + ((size_t)y * w + x) * 4u;
			int left_side = x < w / 2u;

			p[0] = left_side ? 160u : 40u;
			p[1] = left_side ? 110u : 28u;
			p[2] = left_side ? 68u : 18u;
			p[3] = 0u; /* FFXI opaque all-zero alpha */
		}
	}
}

static void fill_foliage_cutout(uint8_t *rgba, uint32_t w, uint32_t h)
{
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			int dx = (int)x - (int)(w / 2u);
			int dy = (int)y - (int)(h / 2u);
			int inside = dx * dx + dy * dy < (int)(w * w / 6u);
			uint8_t *p = rgba + ((size_t)y * w + x) * 4u;

			p[0] = inside ? 56u : 0u;
			p[1] = inside ? 132u : 0u;
			p[2] = inside ? 42u : 0u;
			p[3] = inside ? 0x88u : 0u;
		}
	}
}

static void fill_skin(uint8_t *rgba, uint32_t w, uint32_t h)
{
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			uint8_t *p = rgba + ((size_t)y * w + x) * 4u;

			p[0] = 212u;
			p[1] = 166u;
			p[2] = 138u;
			p[3] = 255u;
		}
	}
}

static void fill_armor(uint8_t *rgba, uint32_t w, uint32_t h)
{
	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			uint8_t *p = rgba + ((size_t)y * w + x) * 4u;
			uint8_t v = ((x ^ y) & 8u) ? 196u : 84u;

			p[0] = v;
			p[1] = v;
			p[2] = (uint8_t)(v + 6u);
			p[3] = 255u;
		}
	}
}

static void test_hash_parity_and_classifier(void)
{
	const uint32_t W = 32u, H = 32u;
	uint8_t rgba[32 * 32 * 4];
	uint8_t dat[65536];
	size_t off = 0, psz = 0, doff = 0, dsz = 0;
	uint8_t *pl;
	uint64_t expected_cobble_hash;
	struct walk_rec rec;
	struct pbr_class_info ci;

	/* Synthetic zone DAT: 0x1c marker + cobble + trim + foliage + vfx. */
	off = append_chunk(dat, off, 0x1cu, NULL, 0);

	fill_cobble(rgba, W, H);
	pl = make_dxt3_payload("model", "s_yuka01", W, H, rgba, &psz, &doff,
			       &dsz);
	expected_cobble_hash = gfx_pbr_hash_tex(
		W, H, PBR_FOURCC('D', 'X', 'T', '3'), pl + doff, dsz);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);

	fill_trim_door(rgba, W, H);
	pl = make_dxt3_payload("model", "s_door01", W, H, rgba, &psz, NULL,
			       NULL);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);

	fill_foliage_cutout(rgba, W, H);
	pl = make_dxt3_payload("model", "s_leaf01", W, H, rgba, &psz, NULL,
			       NULL);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);

	pl = make_dxt3_payload("effect", "clod01", W, H, rgba, &psz, NULL,
			       NULL);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);

	assert(dat_classify_buffer(dat, off) == DAT_PROV_ZONE);
	memset(&rec, 0, sizeof(rec));
	assert(dat_walk_textures(dat, off, "ROM/1/35.DAT", collect_cb, &rec) ==
	       4);

	/* 1. Exact upload-time hash parity with gfx_pbr_hash_tex(). */
	assert(rec.items[0].hash == expected_cobble_hash);
	pbr_classify_tex(&rec.items[0], &ci);
	assert(ci.cls == MAT_COBBLE);
	assert(ci.alpha_mode == ALPHA_OPAQUE);
	assert(ci.dilate_cutout == 0);
	assert(ci.tileable == 1);
	assert(ci.preset.pom_scale > 0.001f);

	/* 2. Non-tileable wooden door with all-zero PS2 opaque alpha. */
	pbr_classify_tex(&rec.items[1], &ci);
	assert(ci.cls == MAT_WOOD);
	assert(ci.alpha_mode == ALPHA_OPAQUE);
	assert(ci.dilate_cutout == 0);
	assert(ci.tileable == 0);
	assert(ci.preset.pom_scale == 0.0f);

	/* 3. Cutout foliage: dark bg needs dilation, never anti-tiled. */
	pbr_classify_tex(&rec.items[2], &ci);
	assert(ci.cls == MAT_FOLIAGE);
	assert(ci.alpha_mode == ALPHA_CUTOUT);
	assert(ci.dilate_cutout == 1);
	assert(ci.tileable == 0);

	/* 4. VFX/sky texture skipped. */
	pbr_classify_tex(&rec.items[3], &ci);
	assert(ci.cls == MAT_SKIP);

	for (int i = 0; i < rec.count; ++i)
		dat_tex_free(&rec.items[i]);

	/* Synthetic UI DAT must skip all textures. */
	off = 0;
	off = append_chunk(dat, off, 0x31u, NULL, 0);
	fill_cobble(rgba, W, H);
	pl = make_dxt3_payload("model", "ui_bg", W, H, rgba, &psz, NULL, NULL);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);
	assert(dat_classify_buffer(dat, off) == DAT_PROV_UI);
	memset(&rec, 0, sizeof(rec));
	assert(dat_walk_textures(dat, off, "ROM/0/1.DAT", collect_cb, &rec) ==
	       1);
	pbr_classify_tex(&rec.items[0], &ci);
	assert(ci.cls == MAT_SKIP);
	dat_tex_free(&rec.items[0]);

	/* Synthetic skeletal DAT: skin + metallic armor. */
	off = 0;
	off = append_chunk(dat, off, 0x2au, NULL, 0);
	fill_skin(rgba, W, H);
	pl = make_dxt3_payload("tim", "hm_hed11", W, H, rgba, &psz, NULL, NULL);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);
	fill_armor(rgba, W, H);
	pl = make_dxt3_payload("tim", "bd_0100", W, H, rgba, &psz, NULL, NULL);
	off = append_chunk(dat, off, 0x20u, pl, psz);
	free(pl);
	assert(dat_classify_buffer(dat, off) == DAT_PROV_SKEL);
	memset(&rec, 0, sizeof(rec));
	assert(dat_walk_textures(dat, off, "ROM/27/87.dat", collect_cb, &rec) ==
	       2);
	pbr_classify_tex(&rec.items[0], &ci);
	assert(ci.cls == MAT_CHAR_SKIN);
	assert(ci.is_char == 1);
	assert(ci.tileable == 0);
	assert(ci.preset.subsurface > 0.3f);

	pbr_classify_tex(&rec.items[1], &ci);
	assert(ci.cls == MAT_CHAR_ARMOR);
	assert(ci.is_char == 1);
	assert(ci.preset.m_hi > 0.5f);
	for (int i = 0; i < rec.count; ++i)
		dat_tex_free(&rec.items[i]);
}

static void test_synth_and_runtime_pack_load(void)
{
	char tmpl[] = "/tmp/xi_pbr_cook_test_XXXXXX";
	char *root = mkdtemp(tmpl);
	char mats[512], pjson[512];
	uint8_t rgba[32 * 32 * 4];
	struct pbr_dat_tex cobble, door;
	struct pbr_class_info ci_cobble, ci_door;
	struct GfxPbrLoadedMat lm;
	FILE *f;

	assert(root != NULL);
	snprintf(mats, sizeof(mats), "%s/materials", root);
	snprintf(pjson, sizeof(pjson), "%s/pack.json", root);
	assert(mkdir(mats, 0755) == 0);

	f = fopen(pjson, "wb");
	assert(f != NULL);
	fprintf(f, "{\"name\":\"cook-test\",\"version\":1,\"priority\":10,");
	fprintf(f, "\"materials_dir\":\"materials\"}\n");
	fclose(f);

	memset(&cobble, 0, sizeof(cobble));
	cobble.hash = 0x1122334455667788ull;
	cobble.w = 32u;
	cobble.h = 32u;
	cobble.provenance = DAT_PROV_ZONE;
	snprintf(cobble.category, sizeof(cobble.category), "model");
	snprintf(cobble.name, sizeof(cobble.name), "s_yuka01");
	cobble.rgba = (uint8_t *)malloc(sizeof(rgba));
	assert(cobble.rgba != NULL);
	fill_cobble(cobble.rgba, 32u, 32u);
	pbr_classify_tex(&cobble, &ci_cobble);
	assert(synth_cook_material(&cobble, &ci_cobble, mats, 2u) == 1);

	memset(&door, 0, sizeof(door));
	door.hash = 0x8877665544332211ull;
	door.w = 32u;
	door.h = 32u;
	door.provenance = DAT_PROV_ZONE;
	snprintf(door.category, sizeof(door.category), "model");
	snprintf(door.name, sizeof(door.name), "s_door01");
	door.rgba = (uint8_t *)malloc(sizeof(rgba));
	assert(door.rgba != NULL);
	fill_trim_door(door.rgba, 32u, 32u);
	pbr_classify_tex(&door, &ci_door);
	assert(synth_cook_material(&door, &ci_door, mats, 2u) == 1);

	/* Mount the cooked pack with the real runtime loader. */
	assert(gfx_pbr_pack_init(root, 1) == 1);
	assert(gfx_pbr_pack_has(cobble.hash) == 1);
	assert(gfx_pbr_pack_has(door.hash) == 1);

	/* Cobble: POM enabled -> BC7 normal+height, antitile + keep_alpha. */
	memset(&lm, 0, sizeof(lm));
	assert(gfx_pbr_pack_load_sync(cobble.hash, &lm) == 1);
	assert(lm.albedo.fmt == GFX_PBR_FMT_BC7);
	assert(lm.albedo.w == 64u && lm.albedo.h == 64u);
	assert(lm.albedo.levels == 7u);
	assert(lm.normal.fmt == GFX_PBR_FMT_BC7);
	assert(lm.orm.fmt == GFX_PBR_FMT_BC7);
	assert((lm.params.flags & PBR_POM) != 0);
	assert((lm.params.flags & PBR_ANTITILE) != 0);
	assert((lm.params.flags & PBR_KEEP_ALPHA) != 0);
	gfx_pbr_loaded_free(&lm);

	/* Wooden door: no POM -> BC5 normal, no antitile. */
	memset(&lm, 0, sizeof(lm));
	assert(gfx_pbr_pack_load_sync(door.hash, &lm) == 1);
	assert(lm.albedo.fmt == GFX_PBR_FMT_BC7);
	assert(lm.normal.fmt == GFX_PBR_FMT_BC5);
	assert(lm.normal.levels == 7u);
	assert(lm.orm.fmt == GFX_PBR_FMT_BC7);
	assert((lm.params.flags & PBR_POM) == 0);
	assert((lm.params.flags & PBR_ANTITILE) == 0);
	assert((lm.params.flags & PBR_KEEP_ALPHA) != 0);
	gfx_pbr_loaded_free(&lm);

	gfx_pbr_pack_shutdown();
	dat_tex_free(&cobble);
	dat_tex_free(&door);

	/* Clean up temp pack files. */
	{
		static const char *const suffixes[] = { "_albedo.dds",
							"_normal.dds",
							"_orm.dds", ".mat" };
		uint64_t hashes[2] = { 0x1122334455667788ull,
				       0x8877665544332211ull };

		for (int h = 0; h < 2; ++h) {
			for (int s = 0; s < 4; ++s) {
				char fp[640];

				snprintf(fp, sizeof(fp), "%s/%016llx%s", mats,
					 (unsigned long long)hashes[h],
					 suffixes[s]);
				unlink(fp);
			}
		}
		unlink(pjson);
		rmdir(mats);
		rmdir(root);
	}
}

static void test_vtable_zone_resolution(void)
{
	char tmpl[] = "/tmp/xi_pbr_vt_test_XXXXXX";
	char *root = mkdtemp(tmpl);
	char p_vt[512], p_ft[512], p_rom2[512], p_vt2[512], p_ft2[512];
	char resolved[512];
	uint8_t vt[400], ft[800];
	FILE *f;

	assert(root != NULL);
	assert(dat_zone_fid(235u) == 335u);
	assert(dat_zone_fid(250u) == 350u);
	assert(dat_zone_fid(256u) == 83956u);
	assert(dat_zone_fid(0u) == 0u);

	snprintf(p_vt, sizeof(p_vt), "%s/VTABLE.DAT", root);
	snprintf(p_ft, sizeof(p_ft), "%s/FTABLE.DAT", root);
	snprintf(p_rom2, sizeof(p_rom2), "%s/ROM2", root);
	snprintf(p_vt2, sizeof(p_vt2), "%s/ROM2/VTABLE2.DAT", root);
	snprintf(p_ft2, sizeof(p_ft2), "%s/ROM2/FTABLE2.DAT", root);
	assert(mkdir(p_rom2, 0755) == 0);

	/* Zone 235 (fid 335) -> ROM/1/35.DAT (x = (1 << 7) | 35 = 163). */
	memset(vt, 0, sizeof(vt));
	memset(ft, 0, sizeof(ft));
	vt[335] = 1u;
	wr_u16(ft + 335u * 2u, (uint16_t)((1u << 7) | 35u));
	f = fopen(p_vt, "wb");
	assert(f && fwrite(vt, 1, sizeof(vt), f) == sizeof(vt));
	fclose(f);
	f = fopen(p_ft, "wb");
	assert(f && fwrite(ft, 1, sizeof(ft), f) == sizeof(ft));
	fclose(f);

	/* Zone 250 (fid 350) -> ROM2/0/25.DAT (x = 25). */
	memset(vt, 0, sizeof(vt));
	memset(ft, 0, sizeof(ft));
	vt[350] = 2u;
	wr_u16(ft + 350u * 2u, 25u);
	f = fopen(p_vt2, "wb");
	assert(f && fwrite(vt, 1, sizeof(vt), f) == sizeof(vt));
	fclose(f);
	f = fopen(p_ft2, "wb");
	assert(f && fwrite(ft, 1, sizeof(ft), f) == sizeof(ft));
	fclose(f);

	assert(dat_resolve_fid(root, dat_zone_fid(235u), resolved,
			       sizeof(resolved)) == 1);
	assert(strstr(resolved, "/ROM/1/35.DAT") != NULL);
	assert(dat_resolve_fid(root, dat_zone_fid(250u), resolved,
			       sizeof(resolved)) == 1);
	assert(strstr(resolved, "/ROM2/0/25.DAT") != NULL);
	assert(dat_resolve_fid(root, 12u, resolved, sizeof(resolved)) == 0);

	unlink(p_vt);
	unlink(p_ft);
	unlink(p_vt2);
	unlink(p_ft2);
	rmdir(p_rom2);
	rmdir(root);
}

int main(void)
{
	test_vtable_zone_resolution();
	test_hash_parity_and_classifier();
	test_synth_and_runtime_pack_load();
	printf("pbr_cook_test: PASS\n");
	return 0;
}
