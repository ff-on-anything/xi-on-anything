/*
 * Backend-neutral glTF 2.0 (.glb) skinned character and shared 3D prop loader.
 *
 * Converts glTF skins, inverse bind matrices, and 4-bone weights into FFXI's
 * 2-bone GfxCharVertex format (skinning directly through SKIN_GLSL / CAST_GLSL)
 * and converts shared 3D foliage/prop meshes into 36-byte FVF 0x152 vertices
 * with local bounds and embedded PBR maps.
 *
 * Include after cgltf.h, gfx.h, and gfx_pbr_pack.h.
 */
#ifndef XI_GFX_PBR_MODEL_H
#define XI_GFX_PBR_MODEL_H

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_pbr_pack.h"

/* Primitives borrow the model's images. The renderer owns the uploads. */
struct pbr_mdl_image {
	struct GfxPbrImage pixels;
	GfxTex *texture;
	int tried;
	struct pbr_mdl_image *next;
	const struct pbr_mdl_image *mr, *occ;
};

struct pbr_mdl_images {
	struct pbr_mdl_image *raw;
	size_t count;
	const cgltf_image *first;
};

static int pbr_mdl_images_init(struct pbr_mdl_images *images,
			       const cgltf_data *data)
{
	if (!data->images_count)
		return 1;
	images->raw = calloc(data->images_count, sizeof(*images->raw));
	if (!images->raw)
		return 0;
	images->count = data->images_count;
	images->first = data->images;
	return 1;
}

static void pbr_mdl_images_free(struct pbr_mdl_images *images)
{
	for (size_t i = 0; i < images->count; i++) {
		struct pbr_mdl_image *raw = &images->raw[i];

		while (raw->next) {
			struct pbr_mdl_image *variant = raw->next;

			raw->next = variant->next;
			gfx_pbr_image_free(&variant->pixels);
			free(variant);
		}
		gfx_pbr_image_free(&raw->pixels);
	}
	free(images->raw);
}

struct GfxPbrCharPrim {
	GfxCharVertex *verts;
	float *uvs;
	uint32_t *indices;
	uint32_t nverts;
	uint32_t nidx;
	struct pbr_mdl_image *albedo, *normal, *orm;
	float base_color[4];
	float nrm;
	float rough;
	float metal;
	float spec;
	float subsurface;
	float sheen;
	int double_sided;
	int alpha_test;
};

struct GfxPbrCharData {
	struct pbr_mdl_images images;
	struct GfxPbrCharPrim *prims;
	uint32_t nprims;
	uint32_t max_bone;
};

struct GfxPbrPropPrim {
	uint8_t *verts; /* 36-byte FVF 0x152 vertices (pos, nrm, col, uv) */
	uint32_t nverts;
	uint32_t ntris;
	struct pbr_mdl_image *albedo, *normal, *orm;
	float nrm;
	float rough;
	float metal;
	float spec;
	float pom;
	float wet;
	float emissive[3];
	int double_sided;
	int alpha_test;
};

struct GfxPbrPropData {
	struct pbr_mdl_images images;
	struct GfxPbrPropPrim *prims;
	uint32_t nprims;
	float mn[3];
	float mx[3];
};

static void pbr_mdl_free_char_prim(struct GfxPbrCharPrim *p)
{
	free(p->verts);
	free(p->uvs);
	free(p->indices);
	memset(p, 0, sizeof(*p));
}

static void gfx_pbr_char_data_free(struct GfxPbrCharData *d)
{
	if (!d)
		return;
	for (uint32_t i = 0; i < d->nprims; ++i)
		pbr_mdl_free_char_prim(&d->prims[i]);
	pbr_mdl_images_free(&d->images);
	free(d->prims);
	memset(d, 0, sizeof(*d));
}

static void pbr_mdl_free_prop_prim(struct GfxPbrPropPrim *p)
{
	free(p->verts);
	memset(p, 0, sizeof(*p));
}

static void gfx_pbr_prop_data_free(struct GfxPbrPropData *d)
{
	if (!d)
		return;
	for (uint32_t i = 0; i < d->nprims; ++i)
		pbr_mdl_free_prop_prim(&d->prims[i]);
	pbr_mdl_images_free(&d->images);
	free(d->prims);
	memset(d, 0, sizeof(*d));
}

/*
 * Parses FFXI bone index from joint names like "bone_12", "Bone12", "b12",
 * "joint_03", "j3", or "12". Returns 1 on match with bone in [0, 255].
 */
static int gfx_pbr_parse_bone_name(const char *name, uint32_t *out_bone)
{
	const char *p = name;
	unsigned long v = 0;

	if (!p || !p[0])
		return 0;
	if (!isdigit((unsigned char)*p)) {
		while (*p && isalpha((unsigned char)*p))
			p++;
		if (*p == '_' || *p == '-' || *p == '.')
			p++;
	}
	if (!isdigit((unsigned char)*p))
		return 0;
	while (isdigit((unsigned char)*p)) {
		v = v * 10ul + (unsigned long)(*p - '0');
		if (v > 255ul)
			return 0;
		p++;
	}
	if (*p != '\0')
		return 0;
	*out_bone = (uint32_t)v;
	return 1;
}

static void pbr_mdl_norm3(float v[3], float fx, float fy, float fz)
{
	float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

	if (l > 1e-6f) {
		v[0] /= l;
		v[1] /= l;
		v[2] /= l;
	} else {
		v[0] = fx;
		v[1] = fy;
		v[2] = fz;
	}
}

static void pbr_mdl_xform_pt(const float m[16], const float p[3], float o[3])
{
	o[0] = m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12];
	o[1] = m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13];
	o[2] = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
}

/* Transforms a normal by the inverse-transpose of the upper-left 3x3 of m. */
static void pbr_mdl_xform_nrm(const float m[16], const float n[3], float o[3])
{
	float a = m[0], b = m[4], c = m[8];
	float d = m[1], e = m[5], f = m[9];
	float g = m[2], h = m[6], k = m[10];
	float c00 = e * k - f * h;
	float c01 = -(d * k - f * g);
	float c02 = d * h - e * g;
	float c10 = -(b * k - c * h);
	float c11 = a * k - c * g;
	float c12 = -(a * h - b * g);
	float c20 = b * f - c * e;
	float c21 = -(a * f - c * d);
	float c22 = a * e - b * d;
	float det = a * c00 + b * c01 + c * c02;

	if (fabsf(det) > 1e-8f) {
		float inv = 1.0f / det;

		o[0] = (c00 * n[0] + c01 * n[1] + c02 * n[2]) * inv;
		o[1] = (c10 * n[0] + c11 * n[1] + c12 * n[2]) * inv;
		o[2] = (c20 * n[0] + c21 * n[1] + c22 * n[2]) * inv;
	} else {
		o[0] = a * n[0] + b * n[1] + c * n[2];
		o[1] = d * n[0] + e * n[1] + f * n[2];
		o[2] = g * n[0] + h * n[1] + k * n[2];
	}
	pbr_mdl_norm3(o, 0.0f, -1.0f, 0.0f);
}

/* Conjugates a glTF Y-up matrix into FFXI Y-down space: S * M * S. */
static void pbr_mdl_flip_y_mat(float m[16])
{
	m[1] = -m[1];
	m[4] = -m[4];
	m[6] = -m[6];
	m[9] = -m[9];
	m[13] = -m[13];
}

static int pbr_mdl_load_cgltf_img(const char *glb_path, const cgltf_image *img,
				  struct GfxPbrImage *out)
{
	memset(out, 0, sizeof(*out));
	if (!img)
		return 0;
	if (img->buffer_view && img->buffer_view->buffer &&
	    img->buffer_view->buffer->data) {
		const uint8_t *raw =
			(const uint8_t *)img->buffer_view->buffer->data +
			img->buffer_view->offset;

		return gfx_pbr_load_image_mem(raw, img->buffer_view->size, out);
	}
	if (img->uri && img->uri[0] && strncmp(img->uri, "data:", 5) != 0) {
		char full[768];
		const char *sl = strrchr(glb_path, '/');
		const char *bs = strrchr(glb_path, '\\');

		if (bs && (!sl || bs > sl))
			sl = bs;
		if (sl) {
			size_t dl = (size_t)(sl - glb_path);

			if (dl + strlen(img->uri) + 2u < sizeof(full)) {
				memcpy(full, glb_path, dl);
				full[dl] = '/';
				snprintf(full + dl + 1u, sizeof(full) - dl - 1u,
					 "%s", img->uri);
				return gfx_pbr_load_image_file(full, out);
			}
		}
		return gfx_pbr_load_image_file(img->uri, out);
	}
	return 0;
}

static struct pbr_mdl_image *pbr_mdl_get_image(struct pbr_mdl_images *images,
					       const char *path,
					       const cgltf_image *src)
{
	struct pbr_mdl_image *map;

	if (!src)
		return NULL;
	map = &images->raw[src - images->first];
	if (!map->tried) {
		map->tried = 1;
		pbr_mdl_load_cgltf_img(path, src, &map->pixels);
	}
	return map->pixels.data ? map : NULL;
}

/* A color or normal map can also supply channels for several ORM maps. */
static struct pbr_mdl_image *pbr_mdl_build_orm(struct pbr_mdl_image *mr,
					       struct pbr_mdl_image *occ)
{
	struct pbr_mdl_image *base, *map;
	struct GfxPbrImage *out;

	if (mr && mr->pixels.fmt != GFX_PBR_FMT_RGBA8)
		mr = NULL;
	if (occ && occ->pixels.fmt != GFX_PBR_FMT_RGBA8)
		occ = NULL;
	base = mr ? mr : occ;
	if (!base)
		return NULL;
	for (map = base->next; map; map = map->next)
		if (map->mr == mr && map->occ == occ)
			return map;

	map = calloc(1, sizeof(*map));
	if (!map)
		return NULL;
	out = &map->pixels;
	*out = base->pixels;
	out->data = malloc(out->data_size);
	if (!out->data) {
		free(map);
		return NULL;
	}
	memcpy(out->data, base->pixels.data, out->data_size);
	for (size_t i = 0; i < (size_t)out->w * out->h; i++) {
		uint8_t *px = out->data + i * 4;

		if (!mr) {
			px[1] = 255;
			px[2] = 0;
		} else if (occ && occ->pixels.w == out->w &&
			   occ->pixels.h == out->h) {
			px[0] = occ->pixels.data[i * 4];
		} else {
			px[0] = 255;
		}
		px[3] = 255;
	}
	map->mr = mr;
	map->occ = occ;
	map->next = base->next;
	base->next = map;
	return map;
}

static void
pbr_mdl_read_mat_imgs(struct pbr_mdl_images *images, const char *glb_path,
		      const cgltf_material *mat, struct pbr_mdl_image **albedo,
		      struct pbr_mdl_image **normal, struct pbr_mdl_image **orm,
		      float *nrm_scale, float *rough, float *metal,
		      float *base_col, float emissive[3], int *alpha_test,
		      int *double_sided)
{
	const cgltf_image *ai = NULL, *ni = NULL, *mri = NULL, *oi = NULL;
	struct pbr_mdl_image *mr, *occ;

	*nrm_scale = 1.0f;
	*rough = 0.72f;
	*metal = 0.0f;
	base_col[0] = base_col[1] = base_col[2] = base_col[3] = 1.0f;
	emissive[0] = emissive[1] = emissive[2] = 0.0f;
	*alpha_test = 0;
	*double_sided = 0;
	if (!mat)
		return;
	if (mat->has_pbr_metallic_roughness) {
		const cgltf_pbr_metallic_roughness *pbr =
			&mat->pbr_metallic_roughness;

		for (int c = 0; c < 4; ++c)
			base_col[c] = pbr->base_color_factor[c];
		*rough = pbr->roughness_factor;
		*metal = pbr->metallic_factor;
		if (pbr->base_color_texture.texture)
			ai = pbr->base_color_texture.texture->image;
		if (pbr->metallic_roughness_texture.texture)
			mri = pbr->metallic_roughness_texture.texture->image;
	}
	if (mat->normal_texture.texture) {
		ni = mat->normal_texture.texture->image;
		*nrm_scale = mat->normal_texture.scale > 0.0f ?
				     mat->normal_texture.scale :
				     1.0f;
	}
	if (mat->occlusion_texture.texture)
		oi = mat->occlusion_texture.texture->image;
	for (int c = 0; c < 3; ++c)
		emissive[c] = mat->emissive_factor[c];
	if (mat->alpha_mode == cgltf_alpha_mode_mask)
		*alpha_test = 1;
	if (mat->double_sided)
		*double_sided = 1;
	*albedo = pbr_mdl_get_image(images, glb_path, ai);
	*normal = pbr_mdl_get_image(images, glb_path, ni);
	mr = pbr_mdl_get_image(images, glb_path, mri);
	occ = pbr_mdl_get_image(images, glb_path, oi);
	*orm = pbr_mdl_build_orm(mr, occ);
}

static void pbr_mdl_build_skin_tables(const struct GfxPbrModelSpec *spec,
				      const cgltf_skin *skin, int flip_y,
				      uint32_t **out_jmap, float **out_ibms,
				      cgltf_size *out_nj)
{
	static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0,
				      0, 0, 1, 0, 0, 0, 0, 1 };
	cgltf_size nj = skin ? skin->joints_count : 0;
	uint32_t *jmap;
	float *ibms;

	*out_jmap = NULL;
	*out_ibms = NULL;
	*out_nj = 0;
	if (!nj || nj > 256u)
		return;
	jmap = (uint32_t *)calloc(nj, sizeof(*jmap));
	ibms = (float *)malloc(nj * 16u * sizeof(float));
	if (!jmap || !ibms) {
		free(jmap);
		free(ibms);
		return;
	}
	for (cgltf_size j = 0; j < nj; ++j) {
		uint32_t b = (uint32_t)j;

		if (j < spec->bone_map_len)
			b = spec->bone_map[j];
		else if (skin->joints[j] && skin->joints[j]->name)
			(void)gfx_pbr_parse_bone_name(skin->joints[j]->name,
						      &b);
		jmap[j] = b & 0xffu;
		if (skin->inverse_bind_matrices &&
		    j < skin->inverse_bind_matrices->count)
			cgltf_accessor_read_float(skin->inverse_bind_matrices,
						  j, ibms + j * 16u, 16);
		else
			memcpy(ibms + j * 16u, id, sizeof(id));
		if (flip_y)
			pbr_mdl_flip_y_mat(ibms + j * 16u);
	}
	*out_jmap = jmap;
	*out_ibms = ibms;
	*out_nj = nj;
}

static void pbr_mdl_pick_top2(const cgltf_uint ji[4], const float wf[4],
			      cgltf_size nj, uint32_t def_bone,
			      const uint32_t *jmap, uint32_t *j0, uint32_t *j1,
			      uint32_t *b0, uint32_t *b1, float *w0, float *w1)
{
	int best0 = 0, best1 = 1;
	float sum;

	for (int k = 1; k < 4; ++k) {
		if (wf[k] > wf[best0])
			best0 = k;
	}
	best1 = best0 == 0 ? 1 : 0;
	for (int k = 0; k < 4; ++k) {
		if (k != best0 && wf[k] > wf[best1])
			best1 = k;
	}
	if (wf[best0] <= 1e-5f || ji[best0] >= nj) {
		*j0 = 0u;
		*j1 = 0u;
		*b0 = def_bone & 0xffu;
		*b1 = def_bone & 0xffu;
		*w0 = 1.0f;
		*w1 = 0.0f;
		return;
	}
	*j0 = (uint32_t)ji[best0];
	*b0 = jmap[*j0];
	if (wf[best1] <= 1e-4f || ji[best1] >= nj) {
		*j1 = *j0;
		*b1 = *b0;
		*w0 = 1.0f;
		*w1 = 0.0f;
		return;
	}
	*j1 = (uint32_t)ji[best1];
	*b1 = jmap[*j1];
	sum = wf[best0] + wf[best1];
	*w0 = wf[best0] / sum;
	*w1 = wf[best1] / sum;
}

static void pbr_mdl_calc_smooth_nrms(const float *pos, uint32_t nverts,
				     const uint32_t *idx, uint32_t nidx,
				     float *nrm_out)
{
	memset(nrm_out, 0, (size_t)nverts * 3u * sizeof(float));
	for (uint32_t t = 0; t + 2u < nidx; t += 3u) {
		uint32_t i0 = idx[t], i1 = idx[t + 1u], i2 = idx[t + 2u];
		const float *p0, *p1, *p2;
		float e1[3], e2[3], fn[3];

		if (i0 >= nverts || i1 >= nverts || i2 >= nverts)
			continue;
		p0 = pos + (size_t)i0 * 3u;
		p1 = pos + (size_t)i1 * 3u;
		p2 = pos + (size_t)i2 * 3u;
		for (int c = 0; c < 3; ++c) {
			e1[c] = p1[c] - p0[c];
			e2[c] = p2[c] - p0[c];
		}
		fn[0] = e1[1] * e2[2] - e1[2] * e2[1];
		fn[1] = e1[2] * e2[0] - e1[0] * e2[2];
		fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
		for (int c = 0; c < 3; ++c) {
			nrm_out[(size_t)i0 * 3u + c] += fn[c];
			nrm_out[(size_t)i1 * 3u + c] += fn[c];
			nrm_out[(size_t)i2 * 3u + c] += fn[c];
		}
	}
	for (uint32_t i = 0; i < nverts; ++i)
		pbr_mdl_norm3(nrm_out + (size_t)i * 3u, 0.0f, -1.0f, 0.0f);
}

static int pbr_mdl_build_char_prim(const struct GfxPbrModelSpec *spec,
				   struct pbr_mdl_images *images,
				   const cgltf_primitive *pr,
				   const float wm[16], const uint32_t *jmap,
				   const float *ibms, cgltf_size nj, int flip_y,
				   struct GfxPbrCharPrim *out,
				   uint32_t *max_bone)
{
	const cgltf_accessor *pa = NULL, *na = NULL, *ta = NULL;
	const cgltf_accessor *ja = NULL, *wa = NULL;
	uint32_t nverts, nidx;
	float *pos = NULL, *nrm = NULL;
	float em_unused[3];
	int has_skin = jmap && ibms && nj > 0;

	memset(out, 0, sizeof(*out));
	if (pr->type != cgltf_primitive_type_triangles)
		return 0;
	for (cgltf_size ai = 0; ai < pr->attributes_count; ++ai) {
		const cgltf_attribute *at = &pr->attributes[ai];

		if (at->type == cgltf_attribute_type_position)
			pa = at->data;
		else if (at->type == cgltf_attribute_type_normal)
			na = at->data;
		else if (at->index == 0 &&
			 at->type == cgltf_attribute_type_texcoord)
			ta = at->data;
		else if (at->index == 0 &&
			 at->type == cgltf_attribute_type_joints)
			ja = at->data;
		else if (at->index == 0 &&
			 at->type == cgltf_attribute_type_weights)
			wa = at->data;
	}
	if (!pa || !pa->count || pa->count > 262144u)
		return 0;
	nverts = (uint32_t)pa->count;
	nidx = pr->indices ? (uint32_t)pr->indices->count : nverts;
	if (nidx < 3u || nidx > 1500000u)
		return 0;
	nidx -= nidx % 3u;
	pos = (float *)malloc((size_t)nverts * 3u * sizeof(float));
	nrm = (float *)malloc((size_t)nverts * 3u * sizeof(float));
	out->verts = (GfxCharVertex *)calloc(nverts, sizeof(GfxCharVertex));
	out->uvs = (float *)calloc((size_t)nverts * 2u, sizeof(float));
	out->indices = (uint32_t *)malloc((size_t)nidx * sizeof(uint32_t));
	if (!pos || !nrm || !out->verts || !out->uvs || !out->indices) {
		free(pos);
		free(nrm);
		pbr_mdl_free_char_prim(out);
		return 0;
	}
	for (uint32_t i = 0; i < nidx; i += 3u) {
		uint32_t i0 = pr->indices ? (uint32_t)cgltf_accessor_read_index(
						    pr->indices, i) :
					    i;
		uint32_t i1 = pr->indices ? (uint32_t)cgltf_accessor_read_index(
						    pr->indices, i + 1u) :
					    i + 1u;
		uint32_t i2 = pr->indices ? (uint32_t)cgltf_accessor_read_index(
						    pr->indices, i + 2u) :
					    i + 2u;

		out->indices[i] = i0 < nverts ? i0 : 0u;
		out->indices[i + 1u] =
			(flip_y ? i2 : i1) < nverts ? (flip_y ? i2 : i1) : 0u;
		out->indices[i + 2u] =
			(flip_y ? i1 : i2) < nverts ? (flip_y ? i1 : i2) : 0u;
	}
	for (uint32_t vi = 0; vi < nverts; ++vi) {
		float vp[3] = { 0, 0, 0 }, wp[3];
		float vn[3] = { 0, -1, 0 }, wn[3];

		cgltf_accessor_read_float(pa, vi, vp, 3);
		if (has_skin)
			memcpy(wp, vp, sizeof(wp));
		else
			pbr_mdl_xform_pt(wm, vp, wp);
		if (flip_y)
			wp[1] = -wp[1];
		for (int c = 0; c < 3; ++c)
			pos[(size_t)vi * 3u + c] =
				wp[c] * spec->scale + spec->offset[c];
		if (na) {
			cgltf_accessor_read_float(na, vi, vn, 3);
			if (has_skin)
				memcpy(wn, vn, sizeof(wn));
			else
				pbr_mdl_xform_nrm(wm, vn, wn);
			if (flip_y)
				wn[1] = -wn[1];
			pbr_mdl_norm3(wn, 0.0f, -1.0f, 0.0f);
			memcpy(nrm + (size_t)vi * 3u, wn, 12);
		}
		if (ta) {
			float uv[2] = { 0, 0 };

			cgltf_accessor_read_float(ta, vi, uv, 2);
			out->uvs[(size_t)vi * 2u + 0] = uv[0];
			out->uvs[(size_t)vi * 2u + 1] = uv[1];
		}
	}
	if (!na)
		pbr_mdl_calc_smooth_nrms(pos, nverts, out->indices, nidx, nrm);
	for (uint32_t vi = 0; vi < nverts; ++vi) {
		const float *vp = pos + (size_t)vi * 3u;
		const float *vn = nrm + (size_t)vi * 3u;
		GfxCharVertex *cv = &out->verts[vi];

		if (has_skin && ja && wa) {
			cgltf_uint ji[4] = { 0, 0, 0, 0 };
			float wf[4] = { 0, 0, 0, 0 };
			uint32_t j0 = 0, j1 = 0, b0 = 0, b1 = 0;
			float w0 = 1.0f, w1 = 0.0f;
			float pa_l[3], pb_l[3], na_l[3], nb_l[3];

			cgltf_accessor_read_uint(ja, vi, ji, 4);
			cgltf_accessor_read_float(wa, vi, wf, 4);
			pbr_mdl_pick_top2(ji, wf, nj, spec->default_bone, jmap,
					  &j0, &j1, &b0, &b1, &w0, &w1);
			pbr_mdl_xform_pt(ibms + (size_t)j0 * 16u, vp, pa_l);
			pbr_mdl_xform_nrm(ibms + (size_t)j0 * 16u, vn, na_l);
			cv->a[0] = pa_l[0] * w0;
			cv->a[1] = pa_l[1] * w0;
			cv->a[2] = pa_l[2] * w0;
			cv->a[3] = w0;
			cv->na[0] = na_l[0] * w0;
			cv->na[1] = na_l[1] * w0;
			cv->na[2] = na_l[2] * w0;
			cv->na[3] = 0.0f;
			if (w1 > 0.0f) {
				pbr_mdl_xform_pt(ibms + (size_t)j1 * 16u, vp,
						 pb_l);
				pbr_mdl_xform_nrm(ibms + (size_t)j1 * 16u, vn,
						  nb_l);
				cv->b[0] = pb_l[0] * w1;
				cv->b[1] = pb_l[1] * w1;
				cv->b[2] = pb_l[2] * w1;
				cv->b[3] = w1;
				cv->nb[0] = nb_l[0] * w1;
				cv->nb[1] = nb_l[1] * w1;
				cv->nb[2] = nb_l[2] * w1;
				cv->nb[3] = 0.0f;
			}
			cv->bones = (b0 & 0xffu) | ((b1 & 0xffu) << 8) |
				    ((b0 & 0xffu) << 16) | ((b1 & 0xffu) << 24);
			if (b0 > *max_bone)
				*max_bone = b0;
			if (w1 > 0.0f && b1 > *max_bone)
				*max_bone = b1;
		} else {
			uint32_t b0 = spec->default_bone & 0xffu;

			cv->a[0] = vp[0];
			cv->a[1] = vp[1];
			cv->a[2] = vp[2];
			cv->a[3] = 1.0f;
			cv->na[0] = vn[0];
			cv->na[1] = vn[1];
			cv->na[2] = vn[2];
			cv->na[3] = 0.0f;
			cv->bones = b0 | (b0 << 8) | (b0 << 16) | (b0 << 24);
			if (b0 > *max_bone)
				*max_bone = b0;
		}
	}
	free(pos);
	free(nrm);
	out->nverts = nverts;
	out->nidx = nidx;
	pbr_mdl_read_mat_imgs(images, spec->glb_path, pr->material,
			      &out->albedo, &out->normal, &out->orm, &out->nrm,
			      &out->rough, &out->metal, out->base_color,
			      em_unused, &out->alpha_test, &out->double_sided);
	out->spec = 1.0f;
	if (spec->double_sided)
		out->double_sided = 1;
	if (spec->alpha_test)
		out->alpha_test = 1;
	return 1;
}

/* Loads a skinned or rigid character/gear/NPC .glb into GfxCharVertex data. */
static int gfx_pbr_load_char_glb(const struct GfxPbrModelSpec *spec,
				 struct GfxPbrCharData *out)
{
	static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0,
				      0, 0, 1, 0, 0, 0, 0, 1 };
	cgltf_options opts;
	cgltf_data *data = NULL;
	int use_nodes, flip_y;
	cgltf_size count;
	uint32_t cap = 0;

	memset(out, 0, sizeof(*out));
	if (!spec || !spec->glb_path[0])
		return 0;
	memset(&opts, 0, sizeof(opts));
	if (cgltf_parse_file(&opts, spec->glb_path, &data) !=
	    cgltf_result_success)
		return 0;
	if (cgltf_load_buffers(&opts, data, spec->glb_path) !=
		    cgltf_result_success ||
	    !pbr_mdl_images_init(&out->images, data)) {
		cgltf_free(data);
		return 0;
	}
	flip_y = spec->space == GFX_PBR_SPACE_GLTF;
	use_nodes = data->nodes_count > 0;
	count = use_nodes ? data->nodes_count : data->meshes_count;
	for (cgltf_size ni = 0; ni < count; ++ni) {
		const cgltf_node *node = use_nodes ? &data->nodes[ni] : NULL;
		const cgltf_mesh *mesh = use_nodes ? node->mesh :
						     &data->meshes[ni];
		const cgltf_skin *skin = use_nodes ? node->skin : NULL;
		float wm[16];
		uint32_t *jmap = NULL;
		float *ibms = NULL;
		cgltf_size nj = 0;

		if (!mesh)
			continue;
		if (!skin && data->skins_count == 1u)
			skin = &data->skins[0];
		if (use_nodes)
			cgltf_node_transform_world(node, wm);
		else
			memcpy(wm, id, sizeof(wm));
		pbr_mdl_build_skin_tables(spec, skin, flip_y, &jmap, &ibms,
					  &nj);
		for (cgltf_size pi = 0; pi < mesh->primitives_count; ++pi) {
			struct GfxPbrCharPrim prim;

			if (!pbr_mdl_build_char_prim(spec, &out->images,
						     &mesh->primitives[pi], wm,
						     jmap, ibms, nj, flip_y,
						     &prim, &out->max_bone))
				continue;
			if (out->nprims == cap) {
				uint32_t ncap = cap ? cap * 2u : 4u;
				struct GfxPbrCharPrim *np =
					(struct GfxPbrCharPrim *)realloc(
						out->prims,
						(size_t)ncap * sizeof(*np));

				if (!np) {
					pbr_mdl_free_char_prim(&prim);
					continue;
				}
				out->prims = np;
				cap = ncap;
			}
			out->prims[out->nprims++] = prim;
		}
		free(jmap);
		free(ibms);
	}
	out->images.first = NULL;
	cgltf_free(data);
	if (!out->nprims)
		gfx_pbr_char_data_free(out);
	return out->nprims > 0;
}

static uint32_t pbr_mdl_pack_bgra(const float col[4])
{
	float r = col[0] < 0.0f ? 0.0f : (col[0] > 1.0f ? 1.0f : col[0]);
	float g = col[1] < 0.0f ? 0.0f : (col[1] > 1.0f ? 1.0f : col[1]);
	float b = col[2] < 0.0f ? 0.0f : (col[2] > 1.0f ? 1.0f : col[2]);
	float a = col[3] < 0.0f ? 0.0f : (col[3] > 1.0f ? 1.0f : col[3]);
	uint32_t ur = (uint32_t)(r * 255.0f + 0.5f);
	uint32_t ug = (uint32_t)(g * 255.0f + 0.5f);
	uint32_t ub = (uint32_t)(b * 255.0f + 0.5f);
	uint32_t ua = (uint32_t)(a * 255.0f + 0.5f);

	return ub | (ug << 8) | (ur << 16) | (ua << 24);
}

static int pbr_mdl_build_prop_prim(const struct GfxPbrModelSpec *spec,
				   struct pbr_mdl_images *images,
				   const cgltf_primitive *pr,
				   const float wm[16], int flip_y,
				   struct GfxPbrPropPrim *out, float mn[3],
				   float mx[3])
{
	const cgltf_accessor *pa = NULL, *na = NULL, *ta = NULL, *ca = NULL;
	cgltf_size nidx;
	uint32_t ntris, nverts;
	float bcf[4] = { 1, 1, 1, 1 };

	memset(out, 0, sizeof(*out));
	if (pr->type != cgltf_primitive_type_triangles)
		return 0;
	for (cgltf_size ai = 0; ai < pr->attributes_count; ++ai) {
		const cgltf_attribute *at = &pr->attributes[ai];

		if (at->type == cgltf_attribute_type_position)
			pa = at->data;
		else if (at->type == cgltf_attribute_type_normal)
			na = at->data;
		else if (at->index == 0 &&
			 at->type == cgltf_attribute_type_texcoord)
			ta = at->data;
		else if (at->index == 0 &&
			 at->type == cgltf_attribute_type_color)
			ca = at->data;
	}
	if (!pa || !pa->count)
		return 0;
	nidx = pr->indices ? pr->indices->count : pa->count;
	ntris = (uint32_t)(nidx / 3u);
	if (!ntris || ntris > 500000u)
		return 0;
	nverts = ntris * 3u;
	out->verts = (uint8_t *)malloc((size_t)nverts * 36u);
	if (!out->verts)
		return 0;
	pbr_mdl_read_mat_imgs(images, spec->glb_path, pr->material,
			      &out->albedo, &out->normal, &out->orm, &out->nrm,
			      &out->rough, &out->metal, bcf, out->emissive,
			      &out->alpha_test, &out->double_sided);
	for (int c = 0; c < 3; ++c)
		bcf[c] = powf(fmaxf(bcf[c], 0.0f), 1.0f / 2.2f);
	for (uint32_t ti = 0; ti < ntris; ++ti) {
		float tp[3][3], tn[3][3], tuv[3][2];
		uint32_t tcol[3];

		for (int k = 0; k < 3; ++k) {
			cgltf_size vi = (cgltf_size)ti * 3u + (cgltf_size)k;
			cgltf_size idx = pr->indices ?
						 cgltf_accessor_read_index(
							 pr->indices, vi) :
						 vi;
			float vp[3] = { 0, 0, 0 }, wp[3];
			float vc[4] = { 1, 1, 1, 1 };

			cgltf_accessor_read_float(pa, idx, vp, 3);
			pbr_mdl_xform_pt(wm, vp, wp);
			if (flip_y)
				wp[1] = -wp[1];
			memcpy(tp[k], wp, 12);
			for (int c = 0; c < 3; ++c) {
				if (wp[c] < mn[c])
					mn[c] = wp[c];
				if (wp[c] > mx[c])
					mx[c] = wp[c];
			}
			if (na) {
				float vn[3] = { 0, 1, 0 };

				cgltf_accessor_read_float(na, idx, vn, 3);
				pbr_mdl_xform_nrm(wm, vn, tn[k]);
				if (flip_y)
					tn[k][1] = -tn[k][1];
				pbr_mdl_norm3(tn[k], 0.0f, -1.0f, 0.0f);
			}
			if (ta) {
				tuv[k][0] = 0.0f;
				tuv[k][1] = 0.0f;
				cgltf_accessor_read_float(ta, idx, tuv[k], 2);
			} else {
				tuv[k][0] = 0.0f;
				tuv[k][1] = 0.0f;
			}
			if (ca)
				cgltf_accessor_read_float(ca, idx, vc, 4);
			for (int c = 0; c < 4; ++c)
				vc[c] *= bcf[c];
			tcol[k] = pbr_mdl_pack_bgra(vc);
		}
		if (!na) {
			int i1 = flip_y ? 2 : 1;
			int i2 = flip_y ? 1 : 2;
			float e1[3], e2[3], fn[3];

			for (int c = 0; c < 3; ++c) {
				e1[c] = tp[i1][c] - tp[0][c];
				e2[c] = tp[i2][c] - tp[0][c];
			}
			fn[0] = e1[1] * e2[2] - e1[2] * e2[1];
			fn[1] = e1[2] * e2[0] - e1[0] * e2[2];
			fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
			pbr_mdl_norm3(fn, 0.0f, -1.0f, 0.0f);
			for (int k = 0; k < 3; ++k)
				memcpy(tn[k], fn, 12);
		}
		for (int k = 0; k < 3; ++k) {
			int s = (flip_y && k > 0) ? (3 - k) : k;
			uint8_t *dst = out->verts + ((size_t)ti * 3u + k) * 36u;

			memcpy(dst + 0, tp[s], 12);
			memcpy(dst + 12, tn[s], 12);
			memcpy(dst + 24, &tcol[s], 4);
			memcpy(dst + 28, tuv[s], 8);
		}
	}
	out->nverts = nverts;
	out->ntris = ntris;
	out->spec = 1.0f;
	for (int c = 0; c < 3; ++c)
		out->emissive[c] += spec->emissive[c];
	if (spec->double_sided)
		out->double_sided = 1;
	if (spec->alpha_test)
		out->alpha_test = 1;
	return 1;
}

/* Loads a shared 3D foliage/prop .glb in local FFXI Y-down space. */
static int gfx_pbr_load_prop_glb(const struct GfxPbrModelSpec *spec,
				 struct GfxPbrPropData *out)
{
	static const float id[16] = { 1, 0, 0, 0, 0, 1, 0, 0,
				      0, 0, 1, 0, 0, 0, 0, 1 };
	cgltf_options opts;
	cgltf_data *data = NULL;
	int use_nodes, flip_y;
	cgltf_size count;
	uint32_t cap = 0;

	memset(out, 0, sizeof(*out));
	for (int c = 0; c < 3; ++c) {
		out->mn[c] = 1e30f;
		out->mx[c] = -1e30f;
	}
	if (!spec || !spec->glb_path[0])
		return 0;
	memset(&opts, 0, sizeof(opts));
	if (cgltf_parse_file(&opts, spec->glb_path, &data) !=
	    cgltf_result_success)
		return 0;
	if (cgltf_load_buffers(&opts, data, spec->glb_path) !=
		    cgltf_result_success ||
	    !pbr_mdl_images_init(&out->images, data)) {
		cgltf_free(data);
		return 0;
	}
	flip_y = spec->space == GFX_PBR_SPACE_GLTF;
	use_nodes = data->nodes_count > 0;
	count = use_nodes ? data->nodes_count : data->meshes_count;
	for (cgltf_size ni = 0; ni < count; ++ni) {
		const cgltf_mesh *mesh = use_nodes ? data->nodes[ni].mesh :
						     &data->meshes[ni];
		float wm[16];

		if (!mesh)
			continue;
		if (use_nodes && data->nodes[ni].name &&
		    !strncmp(data->nodes[ni].name, "_collision", 10))
			continue;
		if (use_nodes)
			cgltf_node_transform_world(&data->nodes[ni], wm);
		else
			memcpy(wm, id, sizeof(wm));
		for (cgltf_size pi = 0; pi < mesh->primitives_count; ++pi) {
			struct GfxPbrPropPrim prim;

			if (!pbr_mdl_build_prop_prim(
				    spec, &out->images, &mesh->primitives[pi],
				    wm, flip_y, &prim, out->mn, out->mx))
				continue;
			if (out->nprims == cap) {
				uint32_t ncap = cap ? cap * 2u : 4u;
				struct GfxPbrPropPrim *np =
					(struct GfxPbrPropPrim *)realloc(
						out->prims,
						(size_t)ncap * sizeof(*np));

				if (!np) {
					pbr_mdl_free_prop_prim(&prim);
					continue;
				}
				out->prims = np;
				cap = ncap;
			}
			out->prims[out->nprims++] = prim;
		}
	}
	out->images.first = NULL;
	cgltf_free(data);
	if (!out->nprims)
		gfx_pbr_prop_data_free(out);
	return out->nprims > 0;
}

/*
 * Builds a D3D row-vector local placement matrix L so v * L * inst.world aligns
 * the loaded 3D prop (in FFXI Y-down space) to the replaced submesh's bounds.
 */
static void gfx_pbr_prop_local_matrix(const struct GfxPbrModelSpec *spec,
				      const float prop_mn[3],
				      const float prop_mx[3],
				      const float sub_center[3],
				      const float sub_extent[3],
				      float out_local[16])
{
	float rad = spec->rot_deg * 0.0174532925f;
	float cr = cosf(rad), sr = sinf(rad);
	float sc = spec->scale > 1e-4f ? spec->scale : 1.0f;
	float px = 0.0f, py = 0.0f, pz = 0.0f;
	float tx = spec->offset[0], ty = spec->offset[1], tz = spec->offset[2];

	if (spec->fit_bounds) {
		float prop_h = prop_mx[1] - prop_mn[1];
		float sub_h = sub_extent[1] * 2.0f;

		if (prop_h > 1e-4f && sub_h > 1e-4f)
			sc = (sub_h / prop_h) * sc;
		/* Center XZ and align ground base (max Y in Y-down space). */
		px = 0.5f * (prop_mn[0] + prop_mx[0]);
		py = prop_mx[1];
		pz = 0.5f * (prop_mn[2] + prop_mx[2]);
		tx += sub_center[0];
		ty += sub_center[1] + sub_extent[1];
		tz += sub_center[2];
	}
	memset(out_local, 0, 64);
	/* Row-vector: x' = sc*(cr*(x-px) - sr*(z-pz)) + tx, etc. */
	out_local[0] = sc * cr;
	out_local[2] = sc * sr;
	out_local[5] = sc;
	out_local[8] = -sc * sr;
	out_local[10] = sc * cr;
	out_local[12] = tx - (px * out_local[0] + pz * out_local[8]);
	out_local[13] = ty - py * out_local[5];
	out_local[14] = tz - (px * out_local[2] + pz * out_local[10]);
	out_local[15] = 1.0f;
}

/*
 * Loads a Layer 3 1:1 zone rebuild .glb into world-space FVF 0x152 primitives.
 * Nodes named "_collision*" are skipped automatically so artists can leave
 * reference walkmeshes in their Blender export.
 */
static int gfx_pbr_load_zone_glb(const struct GfxPbrZoneMesh *zm,
				 struct GfxPbrPropData *out)
{
	struct GfxPbrModelSpec sp;

	if (!zm || !zm->glb_path[0])
		return 0;
	memset(&sp, 0, sizeof(sp));
	sp.kind = GFX_PBR_MODEL_PROP;
	sp.space = zm->space;
	sp.scale = 1.0f;
	sp.double_sided = zm->double_sided;
	sp.alpha_test = zm->alpha_test;
	memcpy(sp.emissive, zm->emissive, sizeof(sp.emissive));
	snprintf(sp.glb_path, sizeof(sp.glb_path), "%s", zm->glb_path);
	if (!gfx_pbr_load_prop_glb(&sp, out))
		return 0;
	for (uint32_t i = 0; i < out->nprims; ++i)
		out->prims[i].wet = zm->wet ? 1.0f : 0.0f;
	return 1;
}

#endif
