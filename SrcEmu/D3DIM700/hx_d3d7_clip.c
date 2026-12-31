/*
 * HX-DOS-X Milestone 4 Phase 4A: 6-Plane Homogeneous Clipper & Primitive Assembly
 *
 * Strictly freestanding C11 (-m32 -march=pentium3 -msse -mno-sse2).
 * Zero SSE2, zero CRT / libgcc.
 */

#include "hx_d3d7_internal.h"

static inline float clip_plane_dist(const HX_D3D7_CVERT *v, uint32_t plane) {
    switch (plane) {
        case 0u: return  v->cw + v->cx; /* left:   x >= -w */
        case 1u: return  v->cw - v->cx; /* right:  x <=  w */
        case 2u: return  v->cw + v->cy; /* bottom: y >= -w */
        case 3u: return  v->cw - v->cy; /* top:    y <=  w */
        case 4u: return  v->cz;         /* near:   z >=  0 */
        default: return  v->cw - v->cz; /* far:    z <=  w */
    }
}

static inline void lerp_cvert(HX_D3D7_CVERT *out,
                              const HX_D3D7_CVERT *a,
                              const HX_D3D7_CVERT *b,
                              float t) {
    out->cx = a->cx + (b->cx - a->cx) * t;
    out->cy = a->cy + (b->cy - a->cy) * t;
    out->cz = a->cz + (b->cz - a->cz) * t;
    out->cw = a->cw + (b->cw - a->cw) * t;
    out->r  = a->r  + (b->r  - a->r)  * t;
    out->g  = a->g  + (b->g  - a->g)  * t;
    out->b  = a->b  + (b->b  - a->b)  * t;
    out->a  = a->a  + (b->a  - a->a)  * t;
    out->sr = a->sr + (b->sr - a->sr) * t;
    out->sg = a->sg + (b->sg - a->sg) * t;
    out->sb = a->sb + (b->sb - a->sb) * t;
    out->sa = a->sa + (b->sa - a->sa) * t;
    out->u0 = a->u0 + (b->u0 - a->u0) * t;
    out->v0 = a->v0 + (b->v0 - a->v0) * t;
    out->u1 = a->u1 + (b->u1 - a->u1) * t;
    out->v1 = a->v1 + (b->v1 - a->v1) * t;
    out->clip_flags = 0u;
}

static inline void project_cvert(const HX_D3D7_DEVICE *dev,
                                 const HX_D3D7_CVERT *cv,
                                 uint32_t is_pretransformed,
                                 HX_D3D7_SVERT *sv) {
    if (is_pretransformed) {
        sv->sx  = cv->cx;
        sv->sy  = cv->cy;
        sv->sz  = cv->cz;
        sv->rhw = (cv->cw > 1e-6f) ? cv->cw : 1.0f;
    } else {
        float rhw = (hx_d3d_fabsf(cv->cw) > 1e-6f) ? (1.0f / cv->cw) : 1.0f;
        float half_w = (float)dev->vp.dwWidth * 0.5f;
        float half_h = (float)dev->vp.dwHeight * 0.5f;
        sv->sx  = (float)dev->vp.dwX + (cv->cx * rhw + 1.0f) * half_w;
        sv->sy  = (float)dev->vp.dwY + (1.0f - cv->cy * rhw) * half_h;
        sv->sz  = dev->vp.dvMinZ + (cv->cz * rhw) * (dev->vp.dvMaxZ - dev->vp.dvMinZ);
        sv->rhw = rhw;
    }
    sv->r   = cv->r;
    sv->g   = cv->g;
    sv->b   = cv->b;
    sv->a   = cv->a;
    sv->sr  = cv->sr;
    sv->sg  = cv->sg;
    sv->sb  = cv->sb;
    sv->fog = cv->sa;
    sv->u0  = cv->u0;
    sv->v0  = cv->v0;
    sv->u1  = cv->u1;
    sv->v1  = cv->v1;
}

static void emit_screen_tri(HX_D3D7_DEVICE *dev,
                            const HX_D3D7_SVERT *v0,
                            const HX_D3D7_SVERT *v1,
                            const HX_D3D7_SVERT *v2) {
    /* Screen-space signed area (Y-down coordinates):
     * Front-facing CW in D3D LH screen space has positive area (e1.x*e2.y - e1.y*e2.x > 0). */
    float area = (v1->sx - v0->sx) * (v2->sy - v0->sy) -
                 (v1->sy - v0->sy) * (v2->sx - v0->sx);
    if (hx_d3d_fabsf(area) < 1e-4f) {
        dev->stats.tris_culled++;
        return;
    }
    uint32_t cull = dev->rs[HX_D3DRS_CULLMODE];
    if (cull == HX_D3DCULL_CCW && area < 0.0f) {
        dev->stats.tris_culled++;
        return;
    }
    if (cull == HX_D3DCULL_CW && area > 0.0f) {
        dev->stats.tris_culled++;
        return;
    }
    /* Ensure consistent winding (positive area) before entering rasterizer */
    if (area < 0.0f) {
        dev->backend->draw_tri(dev, v0, v2, v1);
    } else {
        dev->backend->draw_tri(dev, v0, v1, v2);
    }
    dev->stats.tris_drawn++;
}

static void submit_triangle(HX_D3D7_DEVICE *dev,
                            const HX_D3D7_CVERT *v0,
                            const HX_D3D7_CVERT *v1,
                            const HX_D3D7_CVERT *v2,
                            uint32_t is_pretransformed) {
    dev->stats.tris_submitted++;

    if (is_pretransformed || !dev->rs[HX_D3DRS_CLIPPING]) {
        HX_D3D7_SVERT s0, s1, s2;
        project_cvert(dev, v0, is_pretransformed, &s0);
        project_cvert(dev, v1, is_pretransformed, &s1);
        project_cvert(dev, v2, is_pretransformed, &s2);
        emit_screen_tri(dev, &s0, &s1, &s2);
        return;
    }

    uint32_t clip_or  = v0->clip_flags | v1->clip_flags | v2->clip_flags;
    if (clip_or == 0u) {
        HX_D3D7_SVERT s0, s1, s2;
        project_cvert(dev, v0, 0u, &s0);
        project_cvert(dev, v1, 0u, &s1);
        project_cvert(dev, v2, 0u, &s2);
        emit_screen_tri(dev, &s0, &s1, &s2);
        return;
    }

    uint32_t clip_and = v0->clip_flags & v1->clip_flags & v2->clip_flags;
    if (clip_and != 0u) {
        dev->stats.tris_clipped++;
        return;
    }

    /* Full 6-plane homogeneous Sutherland-Hodgman polygon clip */
    HX_D3D7_CVERT buf_a[HX_D3D7_MAX_CLIP_VERTS];
    HX_D3D7_CVERT buf_b[HX_D3D7_MAX_CLIP_VERTS];
    buf_a[0] = *v0;
    buf_a[1] = *v1;
    buf_a[2] = *v2;
    uint32_t count = 3u;
    HX_D3D7_CVERT *src = buf_a;
    HX_D3D7_CVERT *dst = buf_b;

    dev->stats.tris_clipped++;

    for (uint32_t p = 0u; p < 6u; p++) {
        if ((clip_or & (1u << p)) == 0u) continue;
        uint32_t out_n = 0u;
        const HX_D3D7_CVERT *prev = &src[count - 1u];
        float prev_d = clip_plane_dist(prev, p);
        uint32_t prev_in = (prev_d >= 0.0f) ? 1u : 0u;

        for (uint32_t i = 0u; i < count; i++) {
            const HX_D3D7_CVERT *curr = &src[i];
            float curr_d = clip_plane_dist(curr, p);
            uint32_t curr_in = (curr_d >= 0.0f) ? 1u : 0u;

            if (curr_in != prev_in && out_n < HX_D3D7_MAX_CLIP_VERTS) {
                float denom = prev_d - curr_d;
                float t = (hx_d3d_fabsf(denom) > 1e-7f) ? (prev_d / denom) : 0.0f;
                lerp_cvert(&dst[out_n++], prev, curr, hx_d3d_clampf(t, 0.0f, 1.0f));
            }
            if (curr_in && out_n < HX_D3D7_MAX_CLIP_VERTS) {
                dst[out_n++] = *curr;
            }
            prev = curr;
            prev_d = curr_d;
            prev_in = curr_in;
        }
        count = out_n;
        if (count < 3u) return;
        HX_D3D7_CVERT *tmp = src;
        src = dst;
        dst = tmp;
    }

    HX_D3D7_SVERT s0, s1, s2;
    project_cvert(dev, &src[0], 0u, &s0);
    for (uint32_t i = 1u; i + 1u < count; i++) {
        project_cvert(dev, &src[i], 0u, &s1);
        project_cvert(dev, &src[i + 1u], 0u, &s2);
        emit_screen_tri(dev, &s0, &s1, &s2);
    }
}

static void submit_line(HX_D3D7_DEVICE *dev,
                        const HX_D3D7_CVERT *v0,
                        const HX_D3D7_CVERT *v1,
                        uint32_t is_pretransformed) {
    if (!is_pretransformed && (v0->clip_flags & v1->clip_flags) != 0u) return;
    HX_D3D7_SVERT s0, s1;
    project_cvert(dev, v0, is_pretransformed, &s0);
    project_cvert(dev, v1, is_pretransformed, &s1);
    dev->backend->draw_line(dev, &s0, &s1);
}

static void submit_point(HX_D3D7_DEVICE *dev,
                         const HX_D3D7_CVERT *v0,
                         uint32_t is_pretransformed) {
    if (!is_pretransformed && v0->clip_flags != 0u) return;
    HX_D3D7_SVERT s0;
    project_cvert(dev, v0, is_pretransformed, &s0);
    dev->backend->draw_point(dev, &s0);
}

void hx_d3d7_draw_primitives(HX_D3D7_DEVICE *dev,
                             uint32_t prim_type,
                             const HX_D3D7_CVERT *cverts,
                             uint32_t vert_count,
                             const uint16_t *indices,
                             uint32_t idx_count,
                             uint32_t is_pretransformed) {
    uint32_t n = indices ? idx_count : vert_count;
    if (n == 0u) return;

    #define CV(k) (indices ? &cverts[indices[(k)]] : &cverts[(k)])

    switch (prim_type) {
        case HX_D3DPT_POINTLIST:
            for (uint32_t i = 0u; i < n; i++) {
                uint32_t ix = indices ? indices[i] : i;
                if (ix < vert_count) submit_point(dev, &cverts[ix], is_pretransformed);
            }
            break;

        case HX_D3DPT_LINELIST:
            for (uint32_t i = 0u; i + 1u < n; i += 2u) {
                uint32_t i0 = indices ? indices[i] : i;
                uint32_t i1 = indices ? indices[i + 1u] : (i + 1u);
                if (i0 < vert_count && i1 < vert_count)
                    submit_line(dev, &cverts[i0], &cverts[i1], is_pretransformed);
            }
            break;

        case HX_D3DPT_LINESTRIP:
            for (uint32_t i = 0u; i + 1u < n; i++) {
                uint32_t i0 = indices ? indices[i] : i;
                uint32_t i1 = indices ? indices[i + 1u] : (i + 1u);
                if (i0 < vert_count && i1 < vert_count)
                    submit_line(dev, &cverts[i0], &cverts[i1], is_pretransformed);
            }
            break;

        case HX_D3DPT_TRIANGLELIST:
            for (uint32_t i = 0u; i + 2u < n; i += 3u) {
                uint32_t i0 = indices ? indices[i] : i;
                uint32_t i1 = indices ? indices[i + 1u] : (i + 1u);
                uint32_t i2 = indices ? indices[i + 2u] : (i + 2u);
                if (i0 < vert_count && i1 < vert_count && i2 < vert_count)
                    submit_triangle(dev, &cverts[i0], &cverts[i1], &cverts[i2], is_pretransformed);
            }
            break;

        case HX_D3DPT_TRIANGLESTRIP:
            for (uint32_t i = 0u; i + 2u < n; i++) {
                uint32_t i0 = indices ? indices[i] : i;
                uint32_t i1 = indices ? indices[i + 1u] : (i + 1u);
                uint32_t i2 = indices ? indices[i + 2u] : (i + 2u);
                if (i0 < vert_count && i1 < vert_count && i2 < vert_count) {
                    if (i & 1u)
                        submit_triangle(dev, &cverts[i1], &cverts[i0], &cverts[i2], is_pretransformed);
                    else
                        submit_triangle(dev, &cverts[i0], &cverts[i1], &cverts[i2], is_pretransformed);
                }
            }
            break;

        case HX_D3DPT_TRIANGLEFAN:
            if (n >= 3u) {
                uint32_t i0 = indices ? indices[0] : 0u;
                for (uint32_t i = 1u; i + 1u < n; i++) {
                    uint32_t i1 = indices ? indices[i] : i;
                    uint32_t i2 = indices ? indices[i + 1u] : (i + 1u);
                    if (i0 < vert_count && i1 < vert_count && i2 < vert_count)
                        submit_triangle(dev, &cverts[i0], &cverts[i1], &cverts[i2], is_pretransformed);
                }
            }
            break;

        default:
            break;
    }

    #undef CV
}
