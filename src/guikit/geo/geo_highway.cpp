#if defined(GUIKIT_GEO_WITH_HIGHWAY) && GUIKIT_GEO_WITH_HIGHWAY

#include "guikit/geo/geo_simd.hpp"
#include "keel/math.h"
#include "keel/memory.h"

#undef HWY_TARGET_INCLUDE
#define HWY_TARGET_INCLUDE "guikit/geo/geo_highway.cpp"
#include <hwy/foreach_target.h>
#include <hwy/highway.h>

HWY_BEFORE_NAMESPACE();
namespace guikit::geo::detail::HWY_NAMESPACE {

namespace hn = hwy::HWY_NAMESPACE;

void BlendPremulTileOntoOpaqueCompositeImpl(
    keel::u32* dst,
    const keel::u32* src,
    keel::u8 layerOpacity,
    keel::usize numPx
) {
    if (!dst || !src || layerOpacity == 0u || numPx == 0u) return;
    keel::usize i = 0u;
    const keel::u32 op = keel::as<keel::u32>(layerOpacity);

#if HWY_TARGET != HWY_SCALAR
    const hn::ScalableTag<keel::u32> du32;
    const hn::Repartition<keel::u8, decltype(du32)> d8;
    const hn::Rebind<keel::u16, hn::Half<decltype(d8)>> d16;
    const keel::usize lanes = hn::Lanes(du32);
    const auto vzero32 = hn::Zero(du32);
    const auto vAlphaMask = hn::Set(du32, keel::u32{0xFF000000u});
    const auto v255_32 = hn::Set(du32, keel::u32{255u});
    const auto vrep = hn::Set(du32, keel::u32{0x01010101u});
    const auto v127_16 = hn::Set(d16, keel::u16{127u});
    const auto v255_16 = hn::Set(d16, keel::u16{255u});
    const auto vop16 = hn::Set(d16, keel::as<keel::u16>(op));

    if (layerOpacity == 255u) {
        for (; i + lanes <= numPx; i += lanes) {
            const auto vs = hn::LoadU(du32, src + i);
            if (hn::AllTrue(du32, hn::Eq(vs, vzero32))) {
                continue;
            }
            if (hn::AllTrue(du32, hn::Eq(hn::And(vs, vAlphaMask), vAlphaMask))) {
                hn::StoreU(vs, du32, dst + i);
                continue;
            }
            const auto vd = hn::LoadU(du32, dst + i);
            const auto sa = hn::ShiftRight<24>(vs);
            const auto invA8 = hn::BitCast(d8, hn::Mul(hn::Sub(v255_32, sa), vrep));
            const auto vd8 = hn::BitCast(d8, vd);
            const auto vs8 = hn::BitCast(d8, vs);
            const auto dLo = hn::ShiftRight<8>(hn::Add(hn::Mul(hn::PromoteLowerTo(d16, vd8), hn::PromoteLowerTo(d16, invA8)), v127_16));
            const auto dHi = hn::ShiftRight<8>(hn::Add(hn::Mul(hn::PromoteUpperTo(d16, vd8), hn::PromoteUpperTo(d16, invA8)), v127_16));
            const auto oLo = hn::Min(v255_16, hn::Add(hn::PromoteLowerTo(d16, vs8), dLo));
            const auto oHi = hn::Min(v255_16, hn::Add(hn::PromoteUpperTo(d16, vs8), dHi));
            const auto blended = hn::Or(hn::BitCast(du32, hn::OrderedDemote2To(d8, oLo, oHi)), vAlphaMask);
            const auto isZero = hn::Eq(vs, vzero32);
            const auto out = hn::IfThenElse(isZero, vd, blended);
            hn::StoreU(out, du32, dst + i);
        }
    } else {
        for (; i + lanes <= numPx; i += lanes) {
            const auto vs = hn::LoadU(du32, src + i);
            if (hn::AllTrue(du32, hn::Eq(vs, vzero32))) {
                continue;
            }
            const auto vd = hn::LoadU(du32, dst + i);
            const auto vs8 = hn::BitCast(d8, vs);
            const auto sLo = hn::ShiftRight<8>(hn::Add(hn::Mul(hn::PromoteLowerTo(d16, vs8), vop16), v127_16));
            const auto sHi = hn::ShiftRight<8>(hn::Add(hn::Mul(hn::PromoteUpperTo(d16, vs8), vop16), v127_16));
            const auto sScaled = hn::BitCast(du32, hn::OrderedDemote2To(d8, sLo, sHi));
            const auto sa = hn::ShiftRight<24>(sScaled);
            const auto invA8 = hn::BitCast(d8, hn::Mul(hn::Sub(v255_32, sa), vrep));
            const auto vd8 = hn::BitCast(d8, vd);
            const auto dLo = hn::ShiftRight<8>(hn::Add(hn::Mul(hn::PromoteLowerTo(d16, vd8), hn::PromoteLowerTo(d16, invA8)), v127_16));
            const auto dHi = hn::ShiftRight<8>(hn::Add(hn::Mul(hn::PromoteUpperTo(d16, vd8), hn::PromoteUpperTo(d16, invA8)), v127_16));
            const auto oLo = hn::Min(v255_16, hn::Add(sLo, dLo));
            const auto oHi = hn::Min(v255_16, hn::Add(sHi, dHi));
            const auto blended = hn::Or(hn::BitCast(du32, hn::OrderedDemote2To(d8, oLo, oHi)), vAlphaMask);
            const auto skipMask = hn::Eq(sa, vzero32);
            const auto out = hn::IfThenElse(skipMask, vd, blended);
            hn::StoreU(out, du32, dst + i);
        }
    }
#endif

    if (layerOpacity == 255u) {
        for (; i < numPx; ++i) {
            const keel::u32 s = src[i];
            if (s == 0u) continue;
            const keel::u32 sa = s >> 24u;
            if (sa == 255u) {
                dst[i] = s;
            } else {
                const keel::u32 d = dst[i];
                const keel::u32 invA = 255u - sa;
                const keel::u32 sr = s & 0xFFu;
                const keel::u32 sg = (s >> 8u) & 0xFFu;
                const keel::u32 sb = (s >> 16u) & 0xFFu;
                const keel::u32 dr = keel::min(255u, sr + (((d & 0xFFu) * invA + 127u) >> 8u));
                const keel::u32 dg = keel::min(255u, sg + ((((d >> 8u) & 0xFFu) * invA + 127u) >> 8u));
                const keel::u32 db = keel::min(255u, sb + ((((d >> 16u) & 0xFFu) * invA + 127u) >> 8u));
                dst[i] = 0xFF000000u | (db << 16u) | (dg << 8u) | dr;
            }
        }
    } else {
        for (; i < numPx; ++i) {
            const keel::u32 s = src[i];
            if (s == 0u) continue;
            const keel::u32 sa = ((s >> 24u) * op + 127u) >> 8u;
            if (sa == 0u) continue;
            const keel::u32 sr = ((s & 0xFFu) * op + 127u) >> 8u;
            const keel::u32 sg = (((s >> 8u) & 0xFFu) * op + 127u) >> 8u;
            const keel::u32 sb = (((s >> 16u) & 0xFFu) * op + 127u) >> 8u;
            const keel::u32 d = dst[i];
            const keel::u32 invA = 255u - sa;
            const keel::u32 dr = keel::min(255u, sr + (((d & 0xFFu) * invA + 127u) >> 8u));
            const keel::u32 dg = keel::min(255u, sg + ((((d >> 8u) & 0xFFu) * invA + 127u) >> 8u));
            const keel::u32 db = keel::min(255u, sb + ((((d >> 16u) & 0xFFu) * invA + 127u) >> 8u));
            dst[i] = 0xFF000000u | (db << 16u) | (dg << 8u) | dr;
        }
    }
}

void BlendStraightAlphaTileOntoOpaqueImpl(
    keel::u32* dst,
    const keel::u32* src,
    keel::u8 basemapOpacity,
    keel::usize numPx
) {
    if (!dst || !src || basemapOpacity == 0u || numPx == 0u) return;
    keel::usize i = 0u;
    const keel::u32 op = keel::as<keel::u32>(basemapOpacity);

#if HWY_TARGET != HWY_SCALAR
    const hn::ScalableTag<keel::u32> du32;
    const hn::Repartition<keel::u8, decltype(du32)> d8;
    const hn::Rebind<keel::u16, hn::Half<decltype(d8)>> d16;
    const keel::usize lanes = hn::Lanes(du32);
    const auto vzero32 = hn::Zero(du32);
    const auto vAlphaMask = hn::Set(du32, keel::u32{0xFF000000u});
    const auto v255_32 = hn::Set(du32, keel::u32{255u});
    const auto vrep = hn::Set(du32, keel::u32{0x01010101u});
    const auto v127_16 = hn::Set(d16, keel::u16{127u});
    const auto vop32 = hn::Set(du32, op);

    for (; i + lanes <= numPx; i += lanes) {
        const auto vs = hn::LoadU(du32, src + i);
        const auto rawA = hn::ShiftRight<24>(vs);
        const auto sa = (basemapOpacity == 255u)
            ? rawA
            : hn::ShiftRight<8>(hn::Add(hn::Mul(rawA, vop32), hn::Set(du32, keel::u32{127u})));
        if (hn::AllTrue(du32, hn::Eq(sa, vzero32))) {
            continue;
        }
        if (basemapOpacity == 255u && hn::AllTrue(du32, hn::Eq(sa, v255_32))) {
            hn::StoreU(vs, du32, dst + i);
            continue;
        }
        const auto vd = hn::LoadU(du32, dst + i);
        const auto sa8 = hn::BitCast(d8, hn::Mul(sa, vrep));
        const auto invA8 = hn::BitCast(d8, hn::Mul(hn::Sub(v255_32, sa), vrep));
        const auto vs8 = hn::BitCast(d8, vs);
        const auto vd8 = hn::BitCast(d8, vd);
        const auto sLo = hn::Mul(hn::PromoteLowerTo(d16, vs8), hn::PromoteLowerTo(d16, sa8));
        const auto sHi = hn::Mul(hn::PromoteUpperTo(d16, vs8), hn::PromoteUpperTo(d16, sa8));
        const auto dLo = hn::Mul(hn::PromoteLowerTo(d16, vd8), hn::PromoteLowerTo(d16, invA8));
        const auto dHi = hn::Mul(hn::PromoteUpperTo(d16, vd8), hn::PromoteUpperTo(d16, invA8));
        const auto oLo = hn::ShiftRight<8>(hn::Add(hn::Add(sLo, dLo), v127_16));
        const auto oHi = hn::ShiftRight<8>(hn::Add(hn::Add(sHi, dHi), v127_16));
        const auto blended = hn::Or(hn::BitCast(du32, hn::OrderedDemote2To(d8, oLo, oHi)), vAlphaMask);
        const auto out = hn::IfThenElse(hn::Eq(sa, vzero32), vd, blended);
        hn::StoreU(out, du32, dst + i);
    }
#endif

    if (basemapOpacity == 255u) {
        for (; i < numPx; ++i) {
            const keel::u32 s = src[i];
            const keel::u32 sa = s >> 24u;
            if (sa == 0u) continue;
            if (sa == 255u) {
                dst[i] = s;
            } else {
                const keel::u32 d = dst[i];
                const keel::u32 invA = 255u - sa;
                const keel::u32 dr = ((s & 0xFFu) * sa + (d & 0xFFu) * invA + 127u) >> 8u;
                const keel::u32 dg = (((s >> 8u) & 0xFFu) * sa + ((d >> 8u) & 0xFFu) * invA + 127u) >> 8u;
                const keel::u32 db = (((s >> 16u) & 0xFFu) * sa + ((d >> 16u) & 0xFFu) * invA + 127u) >> 8u;
                dst[i] = 0xFF000000u | (db << 16u) | (dg << 8u) | dr;
            }
        }
    } else {
        for (; i < numPx; ++i) {
            const keel::u32 s = src[i];
            const keel::u32 sa = ((s >> 24u) * op + 127u) >> 8u;
            if (sa == 0u) continue;
            const keel::u32 d = dst[i];
            const keel::u32 invA = 255u - sa;
            const keel::u32 dr = ((s & 0xFFu) * sa + (d & 0xFFu) * invA + 127u) >> 8u;
            const keel::u32 dg = (((s >> 8u) & 0xFFu) * sa + ((d >> 8u) & 0xFFu) * invA + 127u) >> 8u;
            const keel::u32 db = (((s >> 16u) & 0xFFu) * sa + ((d >> 16u) & 0xFFu) * invA + 127u) >> 8u;
            dst[i] = 0xFF000000u | (db << 16u) | (dg << 8u) | dr;
        }
    }
}

void UpscaleParentTileQuadrantImpl(
    keel::u32* dst,
    const keel::u32* src,
    keel::u32 tileSizePx,
    keel::i32 tileX,
    keel::i32 tileY,
    keel::i32 shift
) {
    if (!dst || !src || tileSizePx == 0u || shift <= 0) return;
    const keel::u32 subSpan = keel::max(1u, tileSizePx >> shift);
    const keel::u32 qx = keel::as<keel::u32>(tileX & ((1 << shift) - 1)) * subSpan;
    const keel::u32 qy = keel::as<keel::u32>(tileY & ((1 << shift) - 1)) * subSpan;
    const keel::u32 maxIdx = tileSizePx - 1u;

    for (keel::u32 y = 0u; y < tileSizePx; ++y) {
        const keel::u32 sy = keel::min(maxIdx, qy + (y >> shift));
        const keel::u32* srcRow = src + keel::as<keel::usize>(sy) * tileSizePx;
        keel::u32* dstRow = dst + keel::as<keel::usize>(y) * tileSizePx;
        keel::u32 x = 0u;
#if HWY_TARGET != HWY_SCALAR
        const hn::ScalableTag<keel::u32> du32;
        const hn::Rebind<keel::i32, decltype(du32)> di32;
        const keel::u32 lanes = keel::as<keel::u32>(hn::Lanes(du32));
        if (shift >= 1 && shift <= 3) {
            const auto vq = hn::Set(du32, qx);
            const auto vMax = hn::Set(du32, maxIdx);
            const auto viota = hn::BitCast(du32, hn::Iota(di32, 0));
            if (shift == 1) {
                for (; x + lanes <= tileSizePx; x += lanes) {
                    const auto vidx = hn::Min(hn::Add(vq, hn::ShiftRight<1>(hn::Add(viota, hn::Set(du32, x)))), vMax);
                    hn::StoreU(hn::GatherIndex(du32, srcRow, hn::BitCast(di32, vidx)), du32, dstRow + x);
                }
            } else if (shift == 2) {
                for (; x + lanes <= tileSizePx; x += lanes) {
                    const auto vidx = hn::Min(hn::Add(vq, hn::ShiftRight<2>(hn::Add(viota, hn::Set(du32, x)))), vMax);
                    hn::StoreU(hn::GatherIndex(du32, srcRow, hn::BitCast(di32, vidx)), du32, dstRow + x);
                }
            } else {
                for (; x + lanes <= tileSizePx; x += lanes) {
                    const auto vidx = hn::Min(hn::Add(vq, hn::ShiftRight<3>(hn::Add(viota, hn::Set(du32, x)))), vMax);
                    hn::StoreU(hn::GatherIndex(du32, srcRow, hn::BitCast(di32, vidx)), du32, dstRow + x);
                }
            }
        }
#endif
        for (; x < tileSizePx; ++x) {
            const keel::u32 sx = keel::min(maxIdx, qx + (x >> shift));
            dstRow[x] = srcRow[sx];
        }
    }
}

void DownscaleChildTile2xImpl(
    keel::u32* dst,
    const keel::u32* src,
    keel::u32 tileSizePx,
    keel::i32 dx,
    keel::i32 dy
) {
    if (!dst || !src || tileSizePx < 2u) return;
    const keel::u32 kHalf = tileSizePx >> 1u;
    const keel::u32 dstBaseX = keel::as<keel::u32>(dx) * kHalf;
    const keel::u32 dstBaseY = keel::as<keel::u32>(dy) * kHalf;
    for (keel::u32 y = 0u; y < kHalf; ++y) {
        const keel::u32* srcRow = src + keel::as<keel::usize>(y << 1u) * tileSizePx;
        keel::u32* dstRow = dst + keel::as<keel::usize>(dstBaseY + y) * tileSizePx + dstBaseX;
        keel::u32 x = 0u;
#if HWY_TARGET != HWY_SCALAR
        const hn::ScalableTag<keel::u32> du32;
        const hn::Rebind<keel::i32, decltype(du32)> di32;
        const keel::u32 lanes = keel::as<keel::u32>(hn::Lanes(du32));
        const auto vidxBase = hn::ShiftLeft<1>(hn::Iota(di32, 0));
        for (; x + lanes <= kHalf; x += lanes) {
            const auto vidx = hn::Add(vidxBase, hn::Set(di32, keel::as<keel::i32>(x << 1u)));
            hn::StoreU(hn::GatherIndex(du32, srcRow, vidx), du32, dstRow + x);
        }
#endif
        for (; x < kHalf; ++x) {
            dstRow[x] = srcRow[x << 1u];
        }
    }
}

void ProjectNormRingToTilePxImpl(
    const guikit::Vec2* src,
    guikit::Vec2* dst,
    keel::usize count,
    keel::f32 u0,
    keel::f32 v0,
    keel::f32 invSpanU,
    keel::f32 invSpanV,
    keel::f32& outMinX,
    keel::f32& outMaxX,
    keel::f32& outMinY,
    keel::f32& outMaxY
) {
    keel::f32 minX = 1e30f;
    keel::f32 maxX = -1e30f;
    keel::f32 minY = 1e30f;
    keel::f32 maxY = -1e30f;
    keel::usize i = 0u;

#if HWY_TARGET != HWY_SCALAR
    const hn::ScalableTag<keel::f32> df;
    const keel::usize lanes = hn::Lanes(df);
    const auto vu0 = hn::Set(df, u0);
    const auto vv0 = hn::Set(df, v0);
    const auto vsU = hn::Set(df, invSpanU);
    const auto vsV = hn::Set(df, invSpanV);
    auto vminX = hn::Set(df, minX);
    auto vmaxX = hn::Set(df, maxX);
    auto vminY = hn::Set(df, minY);
    auto vmaxY = hn::Set(df, maxY);

    for (; i + lanes <= count; i += lanes) {
        hn::Vec<decltype(df)> vx;
        hn::Vec<decltype(df)> vy;
        hn::LoadInterleaved2(df, &src[i].x, vx, vy);
        const auto px = hn::Mul(hn::Sub(vx, vu0), vsU);
        const auto py = hn::Mul(hn::Sub(vy, vv0), vsV);
        vminX = hn::Min(vminX, px);
        vmaxX = hn::Max(vmaxX, px);
        vminY = hn::Min(vminY, py);
        vmaxY = hn::Max(vmaxY, py);
        hn::StoreInterleaved2(px, py, df, &dst[i].x);
    }
    if (count >= lanes) {
        minX = hn::ReduceMin(df, vminX);
        maxX = hn::ReduceMax(df, vmaxX);
        minY = hn::ReduceMin(df, vminY);
        maxY = hn::ReduceMax(df, vmaxY);
    }
#endif

    for (; i < count; ++i) {
        const keel::f32 px = (src[i].x - u0) * invSpanU;
        const keel::f32 py = (src[i].y - v0) * invSpanV;
        dst[i] = {px, py};
        if (px < minX) minX = px;
        if (px > maxX) maxX = px;
        if (py < minY) minY = py;
        if (py > maxY) maxY = py;
    }

    outMinX = minX;
    outMaxX = maxX;
    outMinY = minY;
    outMaxY = maxY;
}

} // namespace guikit::geo::detail::HWY_NAMESPACE
HWY_AFTER_NAMESPACE();

#if HWY_ONCE
namespace guikit::geo::detail {
namespace {
HWY_EXPORT(BlendPremulTileOntoOpaqueCompositeImpl);
HWY_EXPORT(BlendStraightAlphaTileOntoOpaqueImpl);
HWY_EXPORT(UpscaleParentTileQuadrantImpl);
HWY_EXPORT(DownscaleChildTile2xImpl);
HWY_EXPORT(ProjectNormRingToTilePxImpl);
} // namespace

void BlendPremulTileOntoOpaqueCompositeHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u8 layerOpacity,
    keel::usize numPx
) noexcept {
    HWY_DYNAMIC_DISPATCH(BlendPremulTileOntoOpaqueCompositeImpl)(dst, src, layerOpacity, numPx);
}

void BlendStraightAlphaTileOntoOpaqueHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u8 basemapOpacity,
    keel::usize numPx
) noexcept {
    HWY_DYNAMIC_DISPATCH(BlendStraightAlphaTileOntoOpaqueImpl)(dst, src, basemapOpacity, numPx);
}

void UpscaleParentTileQuadrantHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u32 tileSizePx,
    keel::i32 tileX,
    keel::i32 tileY,
    keel::i32 shift
) noexcept {
    HWY_DYNAMIC_DISPATCH(UpscaleParentTileQuadrantImpl)(dst, src, tileSizePx, tileX, tileY, shift);
}

void DownscaleChildTile2xHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u32 tileSizePx,
    keel::i32 dx,
    keel::i32 dy
) noexcept {
    HWY_DYNAMIC_DISPATCH(DownscaleChildTile2xImpl)(dst, src, tileSizePx, dx, dy);
}

void ProjectNormRingToTilePxHwy(
    const guikit::Vec2* src,
    guikit::Vec2* dst,
    keel::usize count,
    keel::f32 u0,
    keel::f32 v0,
    keel::f32 invSpanU,
    keel::f32 invSpanV,
    keel::f32& outMinX,
    keel::f32& outMaxX,
    keel::f32& outMinY,
    keel::f32& outMaxY
) noexcept {
    HWY_DYNAMIC_DISPATCH(ProjectNormRingToTilePxImpl)(
        src, dst, count, u0, v0, invSpanU, invSpanV, outMinX, outMaxX, outMinY, outMaxY
    );
}

} // namespace guikit::geo::detail
#endif // HWY_ONCE

#endif // GUIKIT_GEO_WITH_HIGHWAY
