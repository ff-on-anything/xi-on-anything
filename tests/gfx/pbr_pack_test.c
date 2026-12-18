/*
 * Unit tests for gfx_pbr_pack: DDS parsing (BC1/BC3/BC4/BC5/BC7/RGBA8),
 * pack.json priority layering, zone.json loading, and async worker streaming.
 */
#define _DEFAULT_SOURCE
#include "gfx_pbr_pack.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void wr_u32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static size_t build_dds_dx10(uint8_t *out, size_t cap, uint32_t w, uint32_t h,
			     uint32_t mips, uint32_t dxgi, uint32_t block,
			     uint8_t fill)
{
	size_t off = 148u;

	memset(out, 0, cap);
	wr_u32(out + 0, 0x20534444u);
	wr_u32(out + 4, 124u);
	wr_u32(out + 8, 0x1007u | (mips > 1 ? 0x20000u : 0u));
	wr_u32(out + 12, h);
	wr_u32(out + 16, w);
	wr_u32(out + 28, mips);
	wr_u32(out + 76, 32u);
	wr_u32(out + 80, 0x4u);
	memcpy(out + 84, "DX10", 4);
	wr_u32(out + 128, dxgi);
	wr_u32(out + 132, 3u);
	wr_u32(out + 144, 1u);
	for (uint32_t l = 0; l < mips; ++l) {
		uint32_t mw = (w >> l) ? (w >> l) : 1u;
		uint32_t mh = (h >> l) ? (h >> l) : 1u;
		size_t sz = block ? (size_t)((mw + 3u) / 4u) *
					    ((mh + 3u) / 4u) * block :
				    (size_t)mw * mh * 4u;

		assert(off + sz <= cap);
		memset(out + off, (uint8_t)(fill + l), sz);
		off += sz;
	}
	return off;
}

static size_t build_dds_fourcc(uint8_t *out, size_t cap, uint32_t w, uint32_t h,
			       const char fourcc[4], uint32_t block,
			       uint8_t fill)
{
	size_t sz = (size_t)((w + 3u) / 4u) * ((h + 3u) / 4u) * block;

	assert(128u + sz <= cap);
	memset(out, 0, cap);
	wr_u32(out + 0, 0x20534444u);
	wr_u32(out + 4, 124u);
	wr_u32(out + 8, 0x1007u);
	wr_u32(out + 12, h);
	wr_u32(out + 16, w);
	wr_u32(out + 28, 1u);
	wr_u32(out + 76, 32u);
	wr_u32(out + 80, 0x4u);
	memcpy(out + 84, fourcc, 4);
	memset(out + 128, fill, sz);
	return 128u + sz;
}

static void write_file(const char *path, const void *buf, size_t sz)
{
	FILE *f = fopen(path, "wb");

	assert(f != NULL);
	assert(fwrite(buf, 1, sz, f) == sz);
	fclose(f);
}

static void test_dds_parser(void)
{
	uint8_t buf[4096];
	struct GfxPbrImage img;
	size_t sz;

	/* BC7 DX10 SRGB with full 4-level mip chain (8x8 -> 1x1). */
	sz = build_dds_dx10(buf, sizeof(buf), 8, 8, 4, 99, 16, 0x30);
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_BC7);
	assert(img.w == 8 && img.h == 8 && img.levels == 4);
	assert(img.mips[0].offset == 0 && img.mips[0].size == 64);
	assert(img.mips[1].offset == 64 && img.mips[1].size == 16);
	assert(img.mips[2].offset == 80 && img.mips[2].size == 16);
	assert(img.mips[3].offset == 96 && img.mips[3].size == 16);
	assert(img.data_size == 112);
	assert(img.data[0] == 0x30 && img.data[96] == 0x33);
	gfx_pbr_image_free(&img);

	/* Truncated BC7 must fail cleanly. */
	assert(gfx_pbr_parse_dds(buf, sz - 1, &img) == 0);

	/* BC5 DX10 (83) and legacy ATI2. */
	sz = build_dds_dx10(buf, sizeof(buf), 16, 8, 2, 83, 16, 0x50);
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_BC5 && img.levels == 2);
	assert(img.mips[0].size == 128 && img.mips[1].size == 32);
	gfx_pbr_image_free(&img);

	sz = build_dds_fourcc(buf, sizeof(buf), 4, 4, "ATI2", 16, 0x77);
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_BC5 && img.data[0] == 0x77);
	gfx_pbr_image_free(&img);

	/* Legacy DXT1 / DXT5 / ATI1. */
	sz = build_dds_fourcc(buf, sizeof(buf), 8, 4, "DXT1", 8, 0x11);
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_BC1 && img.data_size == 16);
	gfx_pbr_image_free(&img);

	sz = build_dds_fourcc(buf, sizeof(buf), 8, 4, "DXT5", 16, 0x22);
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_BC3 && img.data_size == 32);
	gfx_pbr_image_free(&img);

	sz = build_dds_fourcc(buf, sizeof(buf), 4, 4, "ATI1", 8, 0x44);
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_BC4 && img.data_size == 8);
	gfx_pbr_image_free(&img);

	/* BGRA8 DX10 swaps R and B into RGBA8. */
	sz = build_dds_dx10(buf, sizeof(buf), 2, 2, 1, 87, 0, 0);
	buf[148] = 0x10;
	buf[149] = 0x20;
	buf[150] = 0x30;
	buf[151] = 0xff;
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_RGBA8);
	assert(img.data[0] == 0x30 && img.data[1] == 0x20 &&
	       img.data[2] == 0x10 && img.data[3] == 0xff);
	gfx_pbr_image_free(&img);

	/* Bad magic / zero dimensions rejected. */
	buf[0] = 'X';
	assert(gfx_pbr_parse_dds(buf, sz, &img) == 0);
}

static void test_packs_and_async(void)
{
	char root[] = "/tmp/xi_pbr_test_XXXXXX";
	char p1[512], p2[512], sub[640], fpath[768];
	uint8_t dds[2048];
	size_t sz;
	struct GfxPbrLoadedMat m;
	struct GfxPbrZoneCfg zcfg;
	const char *mat_low = "roughness_scale=0.9\nantitile=0\n";
	const char *mat_hi =
		"roughness_scale=0.35\nantitile=1\nsubsurface=0.6\nsheen=0.4\n";
	const char *pj1 = "{\"name\":\"base\",\"version\":1,\"priority\":10}\n";
	const char *pj2 = "{\"name\":\"hero\",\"version\":1,\"priority\":50}\n";
	char zj[256];

	snprintf(zj, sizeof(zj),
		 "{\"water_y\":8.0,\"hide\":[{\"hash\":\"%s\",%s}]}\n",
		 "0011223344556677", "\"min\":[-1,-2,-3],\"max\":[4,5,6]");
	assert(mkdtemp(root) != NULL);
	snprintf(p1, sizeof(p1), "%s/pack_base", root);
	snprintf(p2, sizeof(p2), "%s/pack_hero", root);
	assert(mkdir(p1, 0755) == 0);
	assert(mkdir(p2, 0755) == 0);

	snprintf(fpath, sizeof(fpath), "%s/pack.json", p1);
	write_file(fpath, pj1, strlen(pj1));
	snprintf(fpath, sizeof(fpath), "%s/pack.json", p2);
	write_file(fpath, pj2, strlen(pj2));

	snprintf(sub, sizeof(sub), "%s/materials", p1);
	assert(mkdir(sub, 0755) == 0);
	snprintf(fpath, sizeof(fpath), "%s/0011223344556677.mat", sub);
	write_file(fpath, mat_low, strlen(mat_low));
	sz = build_dds_dx10(dds, sizeof(dds), 4, 4, 1, 98, 16, 0xaa);
	snprintf(fpath, sizeof(fpath), "%s/0011223344556677_albedo.dds", sub);
	write_file(fpath, dds, sz);
	sz = build_dds_dx10(dds, sizeof(dds), 4, 4, 1, 83, 16, 0xbb);
	snprintf(fpath, sizeof(fpath), "%s/0011223344556677_normal.dds", sub);
	write_file(fpath, dds, sz);

	/* Higher-priority pack overrides albedo and .mat, inherits normal. */
	snprintf(sub, sizeof(sub), "%s/materials", p2);
	assert(mkdir(sub, 0755) == 0);
	snprintf(fpath, sizeof(fpath), "%s/0011223344556677.mat", sub);
	write_file(fpath, mat_hi, strlen(mat_hi));
	sz = build_dds_dx10(dds, sizeof(dds), 4, 4, 1, 98, 16, 0xcc);
	snprintf(fpath, sizeof(fpath), "%s/0011223344556677_albedo.dds", sub);
	write_file(fpath, dds, sz);

	/* Zone override in hero pack. */
	snprintf(sub, sizeof(sub), "%s/zones", p2);
	assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/zones/235", p2);
	assert(mkdir(sub, 0755) == 0);
	snprintf(fpath, sizeof(fpath), "%s/zone.json", sub);
	write_file(fpath, zj, strlen(zj));

	/* Mount parent container directory; auto-discovers both packs. */
	assert(gfx_pbr_pack_init(root, 0) == 2);
	assert(gfx_pbr_pack_has(0x0011223344556677ull) == 1);
	assert(gfx_pbr_pack_has(0xdeadbeefcafebabeull) == 0);

	/* Async worker request and poll. */
	assert(gfx_pbr_pack_request(0x0011223344556677ull) == 1);
	int got = 0;

	for (int tries = 0; tries < 2000 && !got; ++tries) {
		if (gfx_pbr_pack_poll(&m)) {
			got = 1;
			break;
		}
		usleep(1000);
	}
	assert(got == 1);
	assert(m.ok == 1);
	assert(m.hash == 0x0011223344556677ull);
	assert(m.albedo.fmt == GFX_PBR_FMT_BC7 && m.albedo.data[0] == 0xcc);
	assert(m.normal.fmt == GFX_PBR_FMT_BC5 && m.normal.data[0] == 0xbb);
	assert((m.params.flags & PBR_ANTITILE) != 0);
	assert(m.params.rough > 0.34f && m.params.rough < 0.36f);
	assert(m.params.subsurface > 0.59f && m.params.subsurface < 0.61f);
	assert(m.params.sheen > 0.39f && m.params.sheen < 0.41f);
	gfx_pbr_loaded_free(&m);

	/* Zone config loading. */
	assert(gfx_pbr_pack_load_zone(235, &zcfg) == 1);
	assert(zcfg.has_water_y == 1 && zcfg.water_y == 8.0f);
	assert(zcfg.nhides == 1);
	assert(zcfg.hides[0].hash == 0x0011223344556677ull);
	assert(zcfg.hides[0].mn[0] == -1.0f && zcfg.hides[0].mx[2] == 6.0f);
	gfx_pbr_zone_cfg_free(&zcfg);
	assert(gfx_pbr_pack_load_zone(999, &zcfg) == 0);

	gfx_pbr_pack_shutdown();
	assert(gfx_pbr_pack_active() == 0);

	/* Clean up temp dir. */
	snprintf(fpath, sizeof(fpath), "rm -rf '%s'", root);
	assert(system(fpath) == 0);
}

static const uint8_t PNG_1X1[70] = {
	0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
	0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
	0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00,
	0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0x10, 0x32, 0x09, 0xab,
	0x00, 0x00, 0x02, 0x0d, 0x01, 0x15, 0xa9, 0x7e, 0xa5, 0xc6, 0x00, 0x00,
	0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

static void test_hash_and_env(void)
{
	static const uint8_t px1[4] = { 0x12, 0x34, 0x56, 0x78 };
	static const uint8_t px2[4] = { 0x12, 0x34, 0x56, 0x79 };
	struct GfxPbrImage img;
	struct GfxPbrEnvCfg env;
	uint64_t h1 = gfx_pbr_hash_tex(4, 4, 21, px1, sizeof(px1));
	uint64_t h2 = gfx_pbr_hash_tex(4, 4, 21, px1, sizeof(px1));
	uint64_t h3 = gfx_pbr_hash_tex(4, 4, 21, px2, sizeof(px2));
	uint64_t h4 = gfx_pbr_hash_tex(8, 4, 21, px1, sizeof(px1));
	uint64_t h5 = gfx_pbr_hash_tex(4, 4, 22, px1, sizeof(px1));

	assert(h1 != 0 && h1 == h2);
	assert(h1 != h3 && h1 != h4 && h1 != h5);

	/* Decode PNG directly from memory. */
	assert(gfx_pbr_load_image_mem(PNG_1X1, sizeof(PNG_1X1), &img) == 1);
	assert(img.fmt == GFX_PBR_FMT_RGBA8 && img.w == 1 && img.h == 1);
	assert(img.data[0] == 0x12 && img.data[1] == 0x34 &&
	       img.data[2] == 0x56 && img.data[3] == 0x78);
	gfx_pbr_image_free(&img);

	/* Zone atomic round-trip. */
	gfx_pbr_pack_set_zone(235u);
	assert(gfx_pbr_pack_get_zone() == 235u);
	gfx_pbr_pack_set_zone(0u);
	assert(gfx_pbr_pack_get_zone() == 0u);

	/* Environment variable defaults and overrides. */
	unsetenv("FFXI_PBR_PACKS");
	unsetenv("FFXI_PBR_DIR");
	unsetenv("FFXI_PBR_DUMP");
	unsetenv("FFXI_PBR_WATER_Y");
	unsetenv("FFXI_PBR_GLOBAL");
	unsetenv("FFXI_PBR_SYNC");
	unsetenv("FFXI_PBR_NO_RT");
	unsetenv("FFXI_PBR_VRAM_MB");
	gfx_pbr_pack_read_env(&env);
	assert(env.packs == NULL && env.dump == NULL);
	assert(env.global_set == 0 && env.has_water_y == 0);
	assert(env.sync == 0 && env.no_rt == 0);
	assert(env.vram_budget == 512u * 1024u * 1024u);

	setenv("FFXI_PBR_DIR", "/tmp/legacy_dir", 1);
	setenv("FFXI_PBR_GLOBAL", "0", 1);
	setenv("FFXI_PBR_WATER_Y", "6.25", 1);
	setenv("FFXI_PBR_SYNC", "1", 1);
	setenv("FFXI_PBR_NO_RT", "1", 1);
	setenv("FFXI_PBR_VRAM_MB", "128", 1);
	gfx_pbr_pack_read_env(&env);
	assert(strcmp(env.packs, "/tmp/legacy_dir") == 0);
	assert(env.global_set == 1 && env.global_val == 0);
	assert(env.has_water_y == 1 && env.water_y == 6.25f);
	assert(env.sync == 1 && env.no_rt == 1);
	assert(env.vram_budget == 128u * 1024u * 1024u);

	/* FFXI_PBR_PACKS takes precedence over legacy FFXI_PBR_DIR. */
	setenv("FFXI_PBR_PACKS", "/tmp/new_packs", 1);
	setenv("FFXI_PBR_VRAM_MB", "0", 1);
	gfx_pbr_pack_read_env(&env);
	assert(strcmp(env.packs, "/tmp/new_packs") == 0);
	assert(env.vram_budget == 0u);
}

static void test_legacy_and_priority(void)
{
	char root[] = "/tmp/xi_pbr_prio_XXXXXX";
	char p_flat[512], p_low[512], p_hi[512], extra[512];
	char sub[640], fpath[768], list[1200];
	uint8_t dds[2048];
	size_t sz;
	struct GfxPbrLoadedMat m;
	const char *pj_low = "{\"name\":\"low\",\"priority\":10}\n";
	const char *pj_hi = "{\"name\":\"hi\",\"priority\":20}\n";

	assert(mkdtemp(root) != NULL);
	snprintf(p_flat, sizeof(p_flat), "%s/flat", root);
	snprintf(p_low, sizeof(p_low), "%s/low", root);
	snprintf(p_hi, sizeof(p_hi), "%s/hi", root);
	snprintf(extra, sizeof(extra), "%s/extra", root);
	assert(mkdir(p_flat, 0755) == 0);
	assert(mkdir(p_low, 0755) == 0);
	assert(mkdir(p_hi, 0755) == 0);
	assert(mkdir(extra, 0755) == 0);

	/* Legacy flat dir (no pack.json): .dds wins over .png in same pack. */
	snprintf(fpath, sizeof(fpath), "%s/1111222233334444_albedo.png",
		 p_flat);
	write_file(fpath, PNG_1X1, sizeof(PNG_1X1));
	sz = build_dds_dx10(dds, sizeof(dds), 4, 4, 1, 98, 16, 0x42);
	snprintf(fpath, sizeof(fpath), "%s/1111222233334444_albedo.dds",
		 p_flat);
	write_file(fpath, dds, sz);

	assert(gfx_pbr_pack_init(p_flat, 1) == 1);
	assert(gfx_pbr_pack_load_sync(0x1111222233334444ull, &m) == 1);
	assert(m.albedo.fmt == GFX_PBR_FMT_BC7 && m.albedo.data[0] == 0x42);
	gfx_pbr_loaded_free(&m);
	gfx_pbr_pack_shutdown();

	/* Cross-pack priority: high-prio .png overrides low-prio .dds. */
	snprintf(fpath, sizeof(fpath), "%s/pack.json", p_low);
	write_file(fpath, pj_low, strlen(pj_low));
	snprintf(fpath, sizeof(fpath), "%s/pack.json", p_hi);
	write_file(fpath, pj_hi, strlen(pj_hi));

	snprintf(sub, sizeof(sub), "%s/materials", p_low);
	assert(mkdir(sub, 0755) == 0);
	snprintf(fpath, sizeof(fpath), "%s/5555666677778888_albedo.dds", sub);
	write_file(fpath, dds, sz);
	snprintf(fpath, sizeof(fpath), "%s/crate_albedo.dds", sub);
	write_file(fpath, dds, sz);

	snprintf(sub, sizeof(sub), "%s/materials", p_hi);
	assert(mkdir(sub, 0755) == 0);
	snprintf(fpath, sizeof(fpath), "%s/5555666677778888_albedo.png", sub);
	write_file(fpath, PNG_1X1, sizeof(PNG_1X1));

	snprintf(fpath, sizeof(fpath), "%s/crate_albedo.png", extra);
	write_file(fpath, PNG_1X1, sizeof(PNG_1X1));

	snprintf(list, sizeof(list), "%s:%s", p_low, p_hi);
	assert(gfx_pbr_pack_init(list, 1) == 2);
	assert(gfx_pbr_pack_load_sync(0x5555666677778888ull, &m) == 1);
	assert(m.albedo.fmt == GFX_PBR_FMT_RGBA8 && m.albedo.w == 1);
	assert(m.albedo.data[0] == 0x12 && m.albedo.data[3] == 0x78);
	gfx_pbr_loaded_free(&m);

	/* Prop lookup: extra_dir beats packs; pack lookup finds .dds. */
	assert(gfx_pbr_pack_find_prop_tex(extra, "crate", "albedo", fpath,
					  sizeof(fpath)) == 1);
	assert(strstr(fpath, "/extra/crate_albedo.png") != NULL);
	assert(gfx_pbr_pack_find_prop_tex(NULL, "crate", "albedo", fpath,
					  sizeof(fpath)) == 1);
	assert(strstr(fpath, "/low/materials/crate_albedo.dds") != NULL);

	gfx_pbr_pack_shutdown();
	snprintf(fpath, sizeof(fpath), "rm -rf '%s'", root);
	assert(system(fpath) == 0);
}

int main(void)
{
	test_dds_parser();
	test_hash_and_env();
	test_packs_and_async();
	test_legacy_and_priority();
	printf("pbr_pack_test: PASS\n");
	return 0;
}
