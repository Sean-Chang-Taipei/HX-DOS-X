/*
 * HX-DOS-X Milestone 4 Phase 4A: Katmai SSE1 T&L Engine (with HX_NO_SSE Fallback)
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2 instructions, zero CRT / libgcc / libm dependencies.
 */

#include "hx_d3d7_internal.h"

HX_NO_SSE uint32_t hx_d3d7_detect_sse1(void) {
    char env[16];
    uint32_t n = GetEnvironmentVariableA("HX_D3D_NOSSE", env, sizeof(env));
    if (n > 0u && env[0] == '1') {
        return 0u;
    }
    uint32_t eax = 1u, ebx = 0u, ecx = 0u, edx = 0u;
    __asm__ volatile("cpuid"
                     : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
                     : "a"(1u), "c"(0u));
    if ((edx & (1u << 24)) == 0u || (edx & (1u << 25)) == 0u) {
        return 0u; /* CPU lacks FXSR or SSE1 */
    }
    return 1u;
}

void hx_d3d7_mat4_identity(HX_D3DMATRIX *m) {
    hx_d3d_memset(m, 0u, sizeof(*m));
    m->_11 = 1.0f;
    m->_22 = 1.0f;
    m->_33 = 1.0f;
    m->_44 = 1.0f;
}

HX_NO_SSE void hx_d3d7_mat4_mul_scalar(HX_D3DMATRIX *out,
                                       const HX_D3DMATRIX *a,
                                       const HX_D3DMATRIX *b) {
    const float *pa = (const float *)a;
    const float *pb = (const float *)b;
    float tmp[16];
    for (uint32_t r = 0u; r < 4u; r++) {
        for (uint32_t c = 0u; c < 4u; c++) {
            tmp[r * 4u + c] =
                pa[r * 4u + 0u] * pb[0u * 4u + c] +
                pa[r * 4u + 1u] * pb[1u * 4u + c] +
                pa[r * 4u + 2u] * pb[2u * 4u + c] +
                pa[r * 4u + 3u] * pb[3u * 4u + c];
        }
    }
    hx_d3d_memcpy(out, tmp, sizeof(tmp));
}

/* Katmai SSE1 4x4 row-major matrix multiply (movups/shufps/mulps/addps ONLY) */
HX_TARGET_SSE1 void hx_d3d7_mat4_mul_sse1(HX_D3DMATRIX *out,
                                          const HX_D3DMATRIX *a,
                                          const HX_D3DMATRIX *b) {
    float tmp[16] __attribute__((aligned(16)));
    const float *pa = (const float *)a;
    const float *pb = (const float *)b;

    __asm__ volatile(
        "movups   0(%2), %%xmm4\n\t"
        "movups  16(%2), %%xmm5\n\t"
        "movups  32(%2), %%xmm6\n\t"
        "movups  48(%2), %%xmm7\n\t"

        /* Row 0 */
        "movss    0(%1), %%xmm0\n\t"
        "shufps $0x00, %%xmm0, %%xmm0\n\t"
        "mulps  %%xmm4, %%xmm0\n\t"
        "movss    4(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm5, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss    8(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm6, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   12(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm7, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movaps %%xmm0,   0(%0)\n\t"

        /* Row 1 */
        "movss   16(%1), %%xmm0\n\t"
        "shufps $0x00, %%xmm0, %%xmm0\n\t"
        "mulps  %%xmm4, %%xmm0\n\t"
        "movss   20(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm5, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   24(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm6, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   28(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm7, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movaps %%xmm0,  16(%0)\n\t"

        /* Row 2 */
        "movss   32(%1), %%xmm0\n\t"
        "shufps $0x00, %%xmm0, %%xmm0\n\t"
        "mulps  %%xmm4, %%xmm0\n\t"
        "movss   36(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm5, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   40(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm6, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   44(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm7, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movaps %%xmm0,  32(%0)\n\t"

        /* Row 3 */
        "movss   48(%1), %%xmm0\n\t"
        "shufps $0x00, %%xmm0, %%xmm0\n\t"
        "mulps  %%xmm4, %%xmm0\n\t"
        "movss   52(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm5, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   56(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm6, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss   60(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm7, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movaps %%xmm0,  48(%0)\n\t"
        :
        : "r"(tmp), "r"(pa), "r"(pb)
        : "xmm0", "xmm1", "xmm4", "xmm5", "xmm6", "xmm7", "memory"
    );
    hx_d3d_memcpy(out, tmp, sizeof(tmp));
}

void hx_d3d7_update_matrices(HX_D3D7_DEVICE *dev) {
    if (!dev->mat_dirty) return;
    if (dev->use_sse1) {
        hx_d3d7_mat4_mul_sse1(&dev->mat_wv, &dev->mat_world, &dev->mat_view);
        hx_d3d7_mat4_mul_sse1(&dev->mat_wvp, &dev->mat_wv, &dev->mat_proj);
    } else {
        hx_d3d7_mat4_mul_scalar(&dev->mat_wv, &dev->mat_world, &dev->mat_view);
        hx_d3d7_mat4_mul_scalar(&dev->mat_wvp, &dev->mat_wv, &dev->mat_proj);
    }
    dev->mat_dirty = 0u;
}

static inline void xform_pos_sse1(float out[4], const float m[16], float x, float y, float z) {
    float in[4] __attribute__((aligned(16))) = { x, y, z, 1.0f };
    __asm__ volatile(
        "movups   0(%2), %%xmm4\n\t"
        "movups  16(%2), %%xmm5\n\t"
        "movups  32(%2), %%xmm6\n\t"
        "movups  48(%2), %%xmm7\n\t"
        "movss    0(%1), %%xmm0\n\t"
        "shufps $0x00, %%xmm0, %%xmm0\n\t"
        "mulps  %%xmm4, %%xmm0\n\t"
        "movss    4(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm5, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "movss    8(%1), %%xmm1\n\t"
        "shufps $0x00, %%xmm1, %%xmm1\n\t"
        "mulps  %%xmm6, %%xmm1\n\t"
        "addps  %%xmm1, %%xmm0\n\t"
        "addps  %%xmm7, %%xmm0\n\t"
        "movups %%xmm0, 0(%0)\n\t"
        :
        : "r"(out), "r"(in), "r"(m)
        : "xmm0", "xmm1", "xmm4", "xmm5", "xmm6", "xmm7", "memory"
    );
}

HX_NO_SSE static inline void xform_pos_scalar(float out[4], const float m[16], float x, float y, float z) {
    out[0] = x * m[0] + y * m[4] + z * m[8]  + m[12];
    out[1] = x * m[1] + y * m[5] + z * m[9]  + m[13];
    out[2] = x * m[2] + y * m[6] + z * m[10] + m[14];
    out[3] = x * m[3] + y * m[7] + z * m[11] + m[15];
}

static inline uint32_t compute_clip_flags(float cx, float cy, float cz, float cw) {
    uint32_t f = 0u;
    if (cx < -cw) f |= 0x01u;
    if (cx >  cw) f |= 0x02u;
    if (cy < -cw) f |= 0x04u;
    if (cy >  cw) f |= 0x08u;
    if (cz < 0.0f) f |= 0x10u;
    if (cz >  cw) f |= 0x20u;
    return f;
}

static inline void light_vertex(const HX_D3D7_DEVICE *dev,
                                float wx, float wy, float wz,
                                float wnx, float wny, float wnz,
                                uint32_t vdiff, uint32_t vspec,
                                float *or_r, float *or_g, float *or_b, float *or_a,
                                float *os_r, float *os_g, float *os_b) {
    const float inv255 = 1.0f / 255.0f;
    float ga_r = (float)((dev->rs[HX_D3DRS_AMBIENT] >> 16) & 0xFFu) * inv255;
    float ga_g = (float)((dev->rs[HX_D3DRS_AMBIENT] >> 8)  & 0xFFu) * inv255;
    float ga_b = (float)( dev->rs[HX_D3DRS_AMBIENT]        & 0xFFu) * inv255;

    float ar = dev->material.ambient.r,  ag = dev->material.ambient.g,  ab = dev->material.ambient.b;
    float dr = dev->material.diffuse.r,  dg = dev->material.diffuse.g,  db = dev->material.diffuse.b;
    float da = dev->material.diffuse.a;
    float sr = dev->material.specular.r, sg = dev->material.specular.g, sb = dev->material.specular.b;
    float er = dev->material.emissive.r, eg = dev->material.emissive.g, eb = dev->material.emissive.b;

    if (dev->rs[HX_D3DRS_COLORVERTEX]) {
        float c1a = (float)((vdiff >> 24) & 0xFFu) * inv255;
        float c1r = (float)((vdiff >> 16) & 0xFFu) * inv255;
        float c1g = (float)((vdiff >> 8)  & 0xFFu) * inv255;
        float c1b = (float)( vdiff        & 0xFFu) * inv255;
        float c2r = (float)((vspec >> 16) & 0xFFu) * inv255;
        float c2g = (float)((vspec >> 8)  & 0xFFu) * inv255;
        float c2b = (float)( vspec        & 0xFFu) * inv255;
        if (dev->rs[HX_D3DRS_DIFFUSEMATERIALSOURCE] == HX_D3DMCS_COLOR1) {
            dr = c1r; dg = c1g; db = c1b; da = c1a;
        }
        if (dev->rs[HX_D3DRS_AMBIENTMATERIALSOURCE] == HX_D3DMCS_COLOR1) {
            ar = c1r; ag = c1g; ab = c1b;
        }
        if (dev->rs[HX_D3DRS_EMISSIVEMATERIALSOURCE] == HX_D3DMCS_COLOR1) {
            er = c1r; eg = c1g; eb = c1b;
        }
        if (dev->rs[HX_D3DRS_SPECULARMATERIALSOURCE] == HX_D3DMCS_COLOR2) {
            sr = c2r; sg = c2g; sb = c2b;
        }
    }

    float acc_r = er + ar * ga_r;
    float acc_g = eg + ag * ga_g;
    float acc_b = eb + ab * ga_b;
    float spc_r = 0.0f, spc_g = 0.0f, spc_b = 0.0f;

    uint32_t do_spec = dev->rs[HX_D3DRS_SPECULARENABLE];

    for (uint32_t i = 0u; i < HX_D3D7_MAX_LIGHTS; i++) {
        if (!dev->light_enabled[i]) continue;
        const HX_D3DLIGHT7 *l = &dev->lights[i];
        float att = 1.0f;
        float lx = 0.0f, ly = 0.0f, lz = 0.0f;

        if (l->dltType == HX_D3DLIGHT_DIRECTIONAL) {
            lx = -l->dvDirection.x;
            ly = -l->dvDirection.y;
            lz = -l->dvDirection.z;
            float len = hx_d3d_sqrtf(lx * lx + ly * ly + lz * lz);
            if (len > 1e-6f) {
                float inv = 1.0f / len;
                lx *= inv; ly *= inv; lz *= inv;
            }
        } else if (l->dltType == HX_D3DLIGHT_POINT || l->dltType == HX_D3DLIGHT_SPOT) {
            float dx = l->dvPosition.x - wx;
            float dy = l->dvPosition.y - wy;
            float dz = l->dvPosition.z - wz;
            float d2 = dx * dx + dy * dy + dz * dz;
            float d  = hx_d3d_sqrtf(d2);
            if (d > l->dvRange || d < 1e-6f) continue;
            float inv = 1.0f / d;
            lx = dx * inv; ly = dy * inv; lz = dz * inv;
            float denom = l->dvAttenuation0 + l->dvAttenuation1 * d + l->dvAttenuation2 * d2;
            att = (denom > 1e-6f) ? (1.0f / denom) : 1.0f;
        } else {
            continue;
        }

        acc_r += ar * l->dcvAmbient.r * att;
        acc_g += ag * l->dcvAmbient.g * att;
        acc_b += ab * l->dcvAmbient.b * att;

        float ndotl = wnx * lx + wny * ly + wnz * lz;
        if (ndotl > 0.0f) {
            float f = ndotl * att;
            acc_r += dr * l->dcvDiffuse.r * f;
            acc_g += dg * l->dcvDiffuse.g * f;
            acc_b += db * l->dcvDiffuse.b * f;

            if (do_spec && dev->material.power > 0.0f) {
                float hx = lx;
                float hy = ly;
                float hz = lz - 1.0f;
                float hlen = hx_d3d_sqrtf(hx * hx + hy * hy + hz * hz);
                if (hlen > 1e-6f) {
                    float invh = 1.0f / hlen;
                    float ndoth = wnx * (hx * invh) + wny * (hy * invh) + wnz * (hz * invh);
                    if (ndoth > 0.0f) {
                        float sf = hx_d3d_powf_pos(ndoth, dev->material.power) * att;
                        spc_r += sr * l->dcvSpecular.r * sf;
                        spc_g += sg * l->dcvSpecular.g * sf;
                        spc_b += sb * l->dcvSpecular.b * sf;
                    }
                }
            }
        }
    }

    *or_r = hx_d3d_clampf(acc_r, 0.0f, 1.0f);
    *or_g = hx_d3d_clampf(acc_g, 0.0f, 1.0f);
    *or_b = hx_d3d_clampf(acc_b, 0.0f, 1.0f);
    *or_a = hx_d3d_clampf(da, 0.0f, 1.0f);
    *os_r = hx_d3d_clampf(spc_r, 0.0f, 1.0f);
    *os_g = hx_d3d_clampf(spc_g, 0.0f, 1.0f);
    *os_b = hx_d3d_clampf(spc_b, 0.0f, 1.0f);
}

static void tnl_batch_impl(HX_D3D7_DEVICE *dev,
                           uint32_t fvf,
                           const uint8_t *verts,
                           uint32_t stride,
                           const HX_D3DDRAWPRIMITIVESTRIDEDDATA *strided,
                           uint32_t start_vert,
                           uint32_t vert_count,
                           HX_D3D7_CVERT *out_cverts,
                           uint32_t use_sse1) {
    uint32_t pos_type = fvf & HX_D3DFVF_POSITION_MASK;
    uint32_t has_nrm  = (fvf & HX_D3DFVF_NORMAL) ? 1u : 0u;
    uint32_t has_rsv1 = (fvf & HX_D3DFVF_RESERVED1) ? 1u : 0u;
    uint32_t has_diff = (fvf & HX_D3DFVF_DIFFUSE) ? 1u : 0u;
    uint32_t has_spec = (fvf & HX_D3DFVF_SPECULAR) ? 1u : 0u;
    uint32_t ntex     = (fvf & HX_D3DFVF_TEXCOUNT_MASK) >> HX_D3DFVF_TEXCOUNT_SHIFT;

    uint32_t off_nrm  = (pos_type == HX_D3DFVF_XYZRHW) ? 16u : 12u;
    uint32_t off_diff = off_nrm + (has_nrm ? 12u : 0u) + (has_rsv1 ? 4u : 0u);
    uint32_t off_spec = off_diff + (has_diff ? 4u : 0u);
    uint32_t off_tex0 = off_spec + (has_spec ? 4u : 0u);

    const float *mw  = (const float *)&dev->mat_world;
    const float *mwv = (const float *)&dev->mat_wv;
    const float *mvp = (const float *)&dev->mat_wvp;
    const float inv255 = 1.0f / 255.0f;

    uint32_t do_light = (dev->rs[HX_D3DRS_LIGHTING] && has_nrm) ? 1u : 0u;
    uint32_t do_norm  = dev->rs[HX_D3DRS_NORMALIZENORMALS];
    uint32_t do_fog   = (dev->rs[HX_D3DRS_FOGENABLE] &&
                         dev->rs[HX_D3DRS_FOGVERTEXMODE] != HX_D3DFOG_NONE) ? 1u : 0u;
    float fog_start   = hx_d3d_u32_to_f(dev->rs[HX_D3DRS_FOGSTART]);
    float fog_end     = hx_d3d_u32_to_f(dev->rs[HX_D3DRS_FOGEND]);
    float fog_inv     = (fog_end > fog_start) ? (1.0f / (fog_end - fog_start)) : 0.0f;

    if (pos_type != HX_D3DFVF_XYZRHW) {
        hx_d3d7_update_matrices(dev);
    }

    for (uint32_t i = 0u; i < vert_count; i++) {
        uint32_t idx = start_vert + i;
        const float *p_pos;
        const float *p_nrm = HX_NULL;
        const uint32_t *p_diff = HX_NULL;
        const uint32_t *p_spec = HX_NULL;
        const float *p_t0 = HX_NULL;
        const float *p_t1 = HX_NULL;

        if (strided) {
            p_pos = (const float *)((const uint8_t *)strided->position.lpvData + idx * strided->position.dwStride);
            if (has_nrm && strided->normal.lpvData)
                p_nrm = (const float *)((const uint8_t *)strided->normal.lpvData + idx * strided->normal.dwStride);
            if (has_diff && strided->diffuse.lpvData)
                p_diff = (const uint32_t *)((const uint8_t *)strided->diffuse.lpvData + idx * strided->diffuse.dwStride);
            if (has_spec && strided->specular.lpvData)
                p_spec = (const uint32_t *)((const uint8_t *)strided->specular.lpvData + idx * strided->specular.dwStride);
            if (ntex >= 1u && strided->textureCoords[0].lpvData)
                p_t0 = (const float *)((const uint8_t *)strided->textureCoords[0].lpvData + idx * strided->textureCoords[0].dwStride);
            if (ntex >= 2u && strided->textureCoords[1].lpvData)
                p_t1 = (const float *)((const uint8_t *)strided->textureCoords[1].lpvData + idx * strided->textureCoords[1].dwStride);
        } else {
            const uint8_t *v = verts + idx * stride;
            p_pos = (const float *)v;
            if (has_nrm)  p_nrm  = (const float *)(v + off_nrm);
            if (has_diff) p_diff = (const uint32_t *)(v + off_diff);
            if (has_spec) p_spec = (const uint32_t *)(v + off_spec);
            if (ntex >= 1u) p_t0 = (const float *)(v + off_tex0);
            if (ntex >= 2u) p_t1 = (const float *)(v + off_tex0 + 8u);
        }

        HX_D3D7_CVERT *cv = &out_cverts[i];
        uint32_t vdiff = p_diff ? *p_diff : 0xFFFFFFFFu;
        uint32_t vspec = p_spec ? *p_spec : 0x00000000u;

        if (pos_type == HX_D3DFVF_XYZRHW) {
            cv->cx = p_pos[0];
            cv->cy = p_pos[1];
            cv->cz = p_pos[2];
            cv->cw = p_pos[3];
            cv->clip_flags = 0u;
            cv->a = (float)((vdiff >> 24) & 0xFFu) * inv255;
            cv->r = (float)((vdiff >> 16) & 0xFFu) * inv255;
            cv->g = (float)((vdiff >> 8)  & 0xFFu) * inv255;
            cv->b = (float)( vdiff        & 0xFFu) * inv255;
            cv->sr = (float)((vspec >> 16) & 0xFFu) * inv255;
            cv->sg = (float)((vspec >> 8)  & 0xFFu) * inv255;
            cv->sb = (float)( vspec        & 0xFFu) * inv255;
            cv->sa = do_fog ? ((float)((vspec >> 24) & 0xFFu) * inv255) : 1.0f;
        } else {
            float cp[4];
            if (use_sse1) xform_pos_sse1(cp, mvp, p_pos[0], p_pos[1], p_pos[2]);
            else          xform_pos_scalar(cp, mvp, p_pos[0], p_pos[1], p_pos[2]);
            cv->cx = cp[0];
            cv->cy = cp[1];
            cv->cz = cp[2];
            cv->cw = cp[3];
            cv->clip_flags = compute_clip_flags(cp[0], cp[1], cp[2], cp[3]);

            if (do_light && p_nrm) {
                float wx = p_pos[0] * mw[0] + p_pos[1] * mw[4] + p_pos[2] * mw[8]  + mw[12];
                float wy = p_pos[0] * mw[1] + p_pos[1] * mw[5] + p_pos[2] * mw[9]  + mw[13];
                float wz = p_pos[0] * mw[2] + p_pos[1] * mw[6] + p_pos[2] * mw[10] + mw[14];
                float wnx = p_nrm[0] * mw[0] + p_nrm[1] * mw[4] + p_nrm[2] * mw[8];
                float wny = p_nrm[0] * mw[1] + p_nrm[1] * mw[5] + p_nrm[2] * mw[9];
                float wnz = p_nrm[0] * mw[2] + p_nrm[1] * mw[6] + p_nrm[2] * mw[10];
                if (do_norm) {
                    float nl = hx_d3d_sqrtf(wnx * wnx + wny * wny + wnz * wnz);
                    if (nl > 1e-6f) {
                        float inv = 1.0f / nl;
                        wnx *= inv; wny *= inv; wnz *= inv;
                    }
                }
                light_vertex(dev, wx, wy, wz, wnx, wny, wnz, vdiff, vspec,
                             &cv->r, &cv->g, &cv->b, &cv->a,
                             &cv->sr, &cv->sg, &cv->sb);
            } else {
                cv->a = (float)((vdiff >> 24) & 0xFFu) * inv255;
                cv->r = (float)((vdiff >> 16) & 0xFFu) * inv255;
                cv->g = (float)((vdiff >> 8)  & 0xFFu) * inv255;
                cv->b = (float)( vdiff        & 0xFFu) * inv255;
                cv->sr = (float)((vspec >> 16) & 0xFFu) * inv255;
                cv->sg = (float)((vspec >> 8)  & 0xFFu) * inv255;
                cv->sb = (float)( vspec        & 0xFFu) * inv255;
            }

            if (do_fog) {
                float vz = p_pos[0] * mwv[2] + p_pos[1] * mwv[6] + p_pos[2] * mwv[10] + mwv[14];
                cv->sa = hx_d3d_clampf((fog_end - vz) * fog_inv, 0.0f, 1.0f);
            } else {
                cv->sa = 1.0f;
            }
        }

        if (p_t0) { cv->u0 = p_t0[0]; cv->v0 = p_t0[1]; }
        else      { cv->u0 = 0.0f;    cv->v0 = 0.0f; }
        if (p_t1) { cv->u1 = p_t1[0]; cv->v1 = p_t1[1]; }
        else      { cv->u1 = cv->u0;  cv->v1 = cv->v0; }
    }
}

void hx_d3d7_tnl_batch(HX_D3D7_DEVICE *dev,
                       uint32_t fvf,
                       const uint8_t *verts,
                       uint32_t stride,
                       const HX_D3DDRAWPRIMITIVESTRIDEDDATA *strided,
                       uint32_t start_vert,
                       uint32_t vert_count,
                       HX_D3D7_CVERT *out_cverts) {
    tnl_batch_impl(dev, fvf, verts, stride, strided, start_vert, vert_count,
                   out_cverts, dev->use_sse1);
}

void hx_d3d7_cvert_to_tlvert(const HX_D3D7_DEVICE *dev,
                             const HX_D3D7_CVERT *cv,
                             uint32_t out_fvf,
                             uint8_t *out_ptr) {
    float rhw = (hx_d3d_fabsf(cv->cw) > 1e-6f) ? (1.0f / cv->cw) : 1.0f;
    float half_w = (float)dev->vp.dwWidth * 0.5f;
    float half_h = (float)dev->vp.dwHeight * 0.5f;
    float sx = (float)dev->vp.dwX + (cv->cx * rhw + 1.0f) * half_w;
    float sy = (float)dev->vp.dwY + (1.0f - cv->cy * rhw) * half_h;
    float sz = dev->vp.dvMinZ + (cv->cz * rhw) * (dev->vp.dvMaxZ - dev->vp.dvMinZ);

    float *fp = (float *)out_ptr;
    fp[0] = sx; fp[1] = sy; fp[2] = sz; fp[3] = rhw;
    uint32_t off = 16u;
    if (out_fvf & HX_D3DFVF_DIFFUSE) {
        *(uint32_t *)(out_ptr + off) = hx_d3d_pack_argb(cv->a, cv->r, cv->g, cv->b);
        off += 4u;
    }
    if (out_fvf & HX_D3DFVF_SPECULAR) {
        *(uint32_t *)(out_ptr + off) = hx_d3d_pack_argb(cv->sa, cv->sr, cv->sg, cv->sb);
        off += 4u;
    }
    uint32_t ntex = (out_fvf & HX_D3DFVF_TEXCOUNT_MASK) >> HX_D3DFVF_TEXCOUNT_SHIFT;
    if (ntex >= 1u) {
        float *t = (float *)(out_ptr + off);
        t[0] = cv->u0; t[1] = cv->v0;
        off += 8u;
    }
    if (ntex >= 2u) {
        float *t = (float *)(out_ptr + off);
        t[0] = cv->u1; t[1] = cv->v1;
    }
}
