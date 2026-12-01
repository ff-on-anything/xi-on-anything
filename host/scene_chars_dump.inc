/*
 * One frame of the characters as the game draws them, for the 3DS
 * viewer's converter (tools/chars3ds.py). Included by scene.c with the
 * characters (HAVE_CHARS), whose meshes and draw items it records.
 *
 * FFXI_CHAR_DUMP names a folder. FFXI_CHAR_DUMP_AFTER seconds after the
 * first character draw (default 20), one frame's items are kept: each
 * with its mesh (the bone-space vertices mesh_vb builds), the game's index
 * buffer and texture, and its actor's palette as it was then. The next
 * frame writes them to chars_<frame>.xicd, little-endian 32-bit words
 * unless said:
 *   "XICD0002", view[16], projection[16] (floats, D3D row-major), the
 *   counts of meshes, index buffers, textures, bones and items, then
 *   each texture: D3D format, width, height, bytes, the bytes
 *   each mesh: vertices, GfxCharVertex each (72 bytes), uv (8 bytes each)
 *   each index buffer: index size, bytes, the bytes
 *   the bones: 16 floats each (world space, D3D row-major)
 *   each item: mesh, index buffer, first index, primitives, primitive
 *     (GFX_TRIANGLELIST or GFX_TRIANGLESTRIP), texture (~0 none), first
 *     bone, mirrored copy (0 or 1), flags (1: an environment-mapped
 *     material, whose texture's alpha is the reflection's strength)
 */
uint32_t xi_game_entity(uint32_t index); /* host/addons/game.h */

/* the entity fields the dump reads (host/addons/game_fields.inc) */
#define CDUMP_ENTITIES 0x900
#define ENT_POS 0x04
#define ENT_NAME 0x7c
#define ENT_HEADING 0xe4
#define ENT_ACTOR 0xa0
#define ENT_TYPE 0xee
#define ENT_RACE 0xef
#define ENT_LOOK 0xfc
#define ENT_SIZE 0x204

struct cdump_item {
	uint32_t mesh, ib, first, count, prim, tex, bone, mirror, flags;
};

static struct {
	const char *dir;
	uint64_t at_ns; /* when to take a frame; 0 when done */
	int taking; /* this frame's items are kept */
	struct cdump_item *item;
	uint32_t nitem, cap_item;
	float *bones;
	uint32_t nbones, cap_bones, last_pal, last_base, last_nb;
	uint32_t *ids; /* meshes (Mesh index), index buffers, textures */
	uint32_t nids, cap_ids;
	/* each actor: first bone, bones, skeleton (sk2), model */
	uint32_t (*actor)[4];
	uint32_t nactor, cap_actor;
} g_cd;

static void cdump_init(void)
{
	static int checked;
	const char *after;

	if (checked)
		return;
	checked = 1;
	g_cd.dir = getenv("FFXI_CHAR_DUMP");
	if (!g_cd.dir)
		return;
	after = getenv("FFXI_CHAR_DUMP_AFTER");
	g_cd.at_ns = rt_monotonic_ns() +
		     (uint64_t)(after ? atoi(after) : 20) * 1000000000ull;
}

/* a mesh's CPU copy is kept while a dump is still to come */
static int cdump_keep(void)
{
	cdump_init();
	return g_cd.dir && g_cd.at_ns;
}

/*
 * An item chars_take adds: its mesh's vb, the game's index buffer and
 * texture, and the actor's palette.
 */
static void cdump_item(GfxBuf *vb, uint32_t ib_iface, uint32_t first,
		       uint32_t count, uint32_t prim, uint32_t tex_iface,
		       uint32_t pal, uint32_t nb, uint32_t mirror, int env,
		       uint32_t skel, uint32_t model)
{
	struct cdump_item it;
	uint32_t mesh = MESH_SLOTS;

	if (!g_cd.taking)
		return;
	for (uint32_t i = 0; i < MESH_SLOTS; ++i)
		if (g_meshes[i].vb == vb && g_meshes[i].cpu &&
		    g_meshes[i].cpu_uv)
			mesh = i;
	if (mesh == MESH_SLOTS)
		return;
	if (pal != g_cd.last_pal || nb != g_cd.last_nb) {
		if (g_cd.nbones + nb > g_cd.cap_bones) {
			g_cd.cap_bones = (g_cd.nbones + nb) * 2;
			g_cd.bones = realloc(g_cd.bones,
					     (size_t)g_cd.cap_bones * 64);
		}
		memcpy(g_cd.bones + 16 * (size_t)g_cd.nbones, GUEST_PTR(pal),
		       (size_t)nb * 64);
		g_cd.last_base = g_cd.nbones;
		g_cd.last_pal = pal;
		g_cd.last_nb = nb;
		if (g_cd.nactor == g_cd.cap_actor) {
			g_cd.cap_actor = g_cd.cap_actor ? g_cd.cap_actor * 2 :
							  64;
			g_cd.actor =
				realloc(g_cd.actor,
					g_cd.cap_actor * sizeof(*g_cd.actor));
		}
		g_cd.actor[g_cd.nactor][0] = g_cd.nbones;
		g_cd.actor[g_cd.nactor][1] = nb;
		g_cd.actor[g_cd.nactor][2] = skel;
		g_cd.actor[g_cd.nactor++][3] = model;
		g_cd.nbones += nb;
	}
	it = (struct cdump_item){ mesh,		  ib_iface, first,
				  count,	  prim,	    tex_iface,
				  g_cd.last_base, mirror,   env ? 1u : 0u };
	if (g_cd.nitem == g_cd.cap_item) {
		g_cd.cap_item = g_cd.cap_item ? g_cd.cap_item * 2 : 1024;
		g_cd.item =
			realloc(g_cd.item, g_cd.cap_item * sizeof(*g_cd.item));
	}
	g_cd.item[g_cd.nitem++] = it;
}

/* index of id among g_cd.ids from `from` on, added if new; ~0 for none */
static uint32_t cdump_id(uint32_t id, uint32_t from)
{
	if (!id)
		return ~0u;
	for (uint32_t i = from; i < g_cd.nids; ++i)
		if (g_cd.ids[i] == id)
			return i - from;
	if (g_cd.nids == g_cd.cap_ids) {
		g_cd.cap_ids = g_cd.cap_ids ? g_cd.cap_ids * 2 : 1024;
		g_cd.ids = realloc(g_cd.ids, g_cd.cap_ids * sizeof(*g_cd.ids));
	}
	g_cd.ids[g_cd.nids++] = id;
	return g_cd.nids - 1 - from;
}

static void cdump_resources(uint32_t nmesh);

static void cdump_write(void)
{
	uint32_t nmesh, nib, ntex, ib0, tex0, n, fmt, w, h, bytes;
	float view[16], proj[16];
	char path[600];
	FILE *f;

	g_cd.nids = 0;
	for (uint32_t i = 0; i < g_cd.nitem; ++i)
		g_cd.item[i].mesh = cdump_id(g_cd.item[i].mesh + 1, 0);
	nmesh = g_cd.nids;
	ib0 = g_cd.nids;
	for (uint32_t i = 0; i < g_cd.nitem; ++i)
		g_cd.item[i].ib = cdump_id(g_cd.item[i].ib, ib0);
	nib = g_cd.nids - ib0;
	tex0 = g_cd.nids;
	for (uint32_t i = 0; i < g_cd.nitem; ++i) {
		uint32_t t = g_cd.item[i].tex;

		if (t && !d3d8_world_texmem(t, 256, &fmt, &w, &h, &bytes))
			t = 0;
		g_cd.item[i].tex = cdump_id(t, tex0);
	}
	ntex = g_cd.nids - tex0;
	if (!d3d8_get_transform(2, view) || !d3d8_get_transform(3, proj))
		return;

	snprintf(path, sizeof(path), "%s/chars_%08x.xicd", g_cd.dir,
		 g_frame_no);
	f = fopen(path, "wb");
	if (!f) {
		rt_log("[recomp] character dump: cannot write %s\n", path);
		return;
	}
	fwrite("XICD0002", 8, 1, f);
	fwrite(view, sizeof(view), 1, f);
	fwrite(proj, sizeof(proj), 1, f);
	fwrite(&nmesh, 4, 1, f);
	fwrite(&nib, 4, 1, f);
	fwrite(&ntex, 4, 1, f);
	fwrite(&g_cd.nbones, 4, 1, f);
	fwrite(&g_cd.nitem, 4, 1, f);
	for (uint32_t i = 0; i < ntex; ++i) {
		uint32_t hd[4], mem;

		mem = d3d8_world_texmem(g_cd.ids[tex0 + i], 256, &hd[0], &hd[1],
					&hd[2], &hd[3]);
		fwrite(hd, sizeof(hd), 1, f);
		fwrite(GUEST_PTR(mem), 1, hd[3], f);
	}
	for (uint32_t i = 0; i < nmesh; ++i) {
		const Mesh *m = &g_meshes[g_cd.ids[i] - 1];

		fwrite(&m->n, 4, 1, f);
		fwrite(m->cpu, sizeof(GfxCharVertex), m->n, f);
		fwrite(m->cpu_uv, 8, m->n, f);
	}
	for (uint32_t i = 0; i < nib; ++i) {
		uint32_t mem = d3d8_world_vmem(g_cd.ids[ib0 + i], &n), isize;

		d3d8_world_ibuf_info(g_cd.ids[ib0 + i], &bytes, &isize);
		fwrite(&isize, 4, 1, f);
		fwrite(&n, 4, 1, f);
		fwrite(GUEST_PTR(mem), 1, n, f);
	}
	fwrite(g_cd.bones, 64, g_cd.nbones, f);
	fwrite(g_cd.item, sizeof(*g_cd.item), g_cd.nitem, f);
	fclose(f);
	cdump_resources(nmesh);
	rt_log("[recomp] character dump: %s: %u items, %u meshes, %u index buffers, %u textures, %u bones\n",
	       path, g_cd.nitem, nmesh, nib, ntex, g_cd.nbones);
}

/* hex of n guest bytes from a, a line */
static void cdump_hex(FILE *f, const char *what, uint32_t a, uint32_t n)
{
	fprintf(f, "%s %08x", what, a);
	for (uint32_t i = 0; i < n; ++i)
		fprintf(f, "%s%02x", i % 16 ? "" : " ", rd8(a + i));
	fputc('\n', f);
}

/*
 * A command stream's first triangle list or strip, which loading leaves
 * as it is in the file (only the texture records change): it tells apart
 * files whose meshes share their vertices but not their texture
 * coordinates.
 */
static uint32_t cdump_first_tri(uint32_t p)
{
	for (uint32_t guard = 0; p && guard < 10000; ++guard) {
		uint16_t op = rd16(p);
		uint32_t n = rd16(p + 2);

		if (op == 0xffff)
			break;
		if (op & 0x8000)
			p += ((op >> 4) & 15) == 0 ? 0x12 : 0x2e;
		else if (op == 0x54 || op == 0x5453)
			return p;
		else if (op == 0x43)
			p += 4 + n * 10;
		else if (op == 0x4353)
			p += 0xc + n * 2;
		else
			break;
	}
	return p;
}

/*
 * Beside the dump, each mesh's resource as the game holds it (the bytes
 * around it and its first source vertices), to find it in the game's
 * files (tools/xidat.py).
 */
static void cdump_resources(uint32_t nmesh)
{
	char path[600];
	FILE *f;

	snprintf(path, sizeof(path), "%s/chars_%08x.res", g_cd.dir, g_frame_no);
	f = fopen(path, "w");
	if (!f)
		return;
	for (uint32_t i = 0; i < nmesh; ++i) {
		const Mesh *m = &g_meshes[g_cd.ids[i] - 1];
		uint32_t counts = rd32(m->res + 0x42);

		fprintf(f, "mesh %u res %08x src %08x rigid %u weighted %u\n",
			i, m->res, m->src, rd16(counts), rd16(counts + 2));
		cdump_hex(f, "head", m->res - 0x40, 0x100);
		cdump_hex(f, "src", m->src, 0x40);
		cdump_hex(f, "tri", cdump_first_tri(rd32(m->res + 0x36)), 0x28);
	}
	for (uint32_t i = 0; i < g_cd.nactor; ++i) {
		const uint32_t *a = g_cd.actor[i];

		fprintf(f,
			"actor %u bone %u bones %u skeleton %08x model %08x\n",
			i, a[0], a[1], a[2], a[3]);
		if (a[2])
			cdump_hex(f, "skel", a[2] - 0x40, 0x140);
	}
	/*
	 * The entities, to tell each actor's race and equipment (Look: the
	 * nine model ids, face to ranged) when its files are looked up. Those
	 * the game made no actor for are written too (actor 0): it makes
	 * actors only for some of a crowd, and a converter can make the rest.
	 */
	for (uint32_t i = 0; i < CDUMP_ENTITIES; ++i) {
		uint32_t e = xi_game_entity(i);

		if (!e)
			continue;
		fprintf(f,
			"entity %u actor %08x type %u race %u at %.3f %.3f %.3f "
			"yaw %.4f heading %.4f size %.4f name %.16s\n",
			i, rd32(e + ENT_ACTOR), rd8(e + ENT_TYPE),
			rd8(e + ENT_RACE), rdf32(e + ENT_POS),
			rdf32(e + ENT_POS + 4), rdf32(e + ENT_POS + 8),
			rdf32(e + ENT_POS + 0x14), rdf32(e + ENT_HEADING),
			rdf32(e + ENT_SIZE),
			(const char *)GUEST_PTR(e + ENT_NAME));
		cdump_hex(f, "look", e + ENT_LOOK, 0x12);
	}
	fclose(f);
}

/* once a frame, before its character draws */
static void cdump_frame(void)
{
	cdump_init();
	if (!g_cd.dir)
		return;
	if (g_cd.taking) {
		g_cd.taking = 0;
		cdump_write();
		g_cd.at_ns = 0;
		return;
	}
	if (g_cd.at_ns && rt_monotonic_ns() >= g_cd.at_ns) {
		g_cd.taking = 1;
		g_cd.nitem = 0;
		g_cd.nbones = 0;
		g_cd.nactor = 0;
		g_cd.last_pal = 0;
	}
}
