#pragma once

#include "guikit/core/geometry.hpp"
#include "keel/core.h"

namespace guikit::geo::detail {

#if defined(GUIKIT_GEO_WITH_HIGHWAY) && GUIKIT_GEO_WITH_HIGHWAY

void BlendPremulTileOntoOpaqueCompositeHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u8 layerOpacity,
    keel::usize numPx
) noexcept;

void BlendStraightAlphaTileOntoOpaqueHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u8 basemapOpacity,
    keel::usize numPx
) noexcept;

void UpscaleParentTileQuadrantHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u32 tileSizePx,
    keel::i32 tileX,
    keel::i32 tileY,
    keel::i32 shift
) noexcept;

void DownscaleChildTile2xHwy(
    keel::u32* dst,
    const keel::u32* src,
    keel::u32 tileSizePx,
    keel::i32 dx,
    keel::i32 dy
) noexcept;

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
) noexcept;

#endif // GUIKIT_GEO_WITH_HIGHWAY

} // namespace guikit::geo::detail
