#include "guikit/geo/geo_json_io.hpp"

#include "guikit/core/assets.hpp"
#include "guikit/geo/polygon_triangulator.hpp"
#include "keel/algo.h"
#include "keel/format.h"
#include "keel/fs.h"
#include "keel/json.h"
#include "keel/math.h"
#include "keel/number.h"

namespace guikit::geo {

void RegisterEmbeddedAssets() noexcept;

namespace {

using keel::json::ArrayView;
using keel::json::MemberView;
using keel::json::ObjectView;
using keel::json::ParseOptions;
using keel::json::ValueView;
using keel::json::WriteOptions;
using keel::json::Writer;

// ============================================================================
// Coordinate Extraction from keel::json::ValueView
// ============================================================================

[[nodiscard]] bool ReadCoordPair(
    ValueView arr,
    keel::i32 srsId,
    guikit::GeoCoord& out,
    keel::f64* outOptionalZ = nullptr
) noexcept {
    if (!arr.is_array() || arr.size() < 2u) return false;
    const auto x = arr[0u].as_f64();
    const auto y = arr[1u].as_f64();
    if (!x.has_value() || !y.has_value() || !keel::is_finite(*x) || !keel::is_finite(*y)) {
        return false;
    }
    if (outOptionalZ != nullptr && arr.size() >= 3u) {
        if (const auto z = arr[2u].as_f64(); z.has_value() && keel::is_finite(*z)) {
            *outOptionalZ = *z;
        }
    }
    out = SrsTransform::ToWgs84(*x, *y, srsId);
    return true;
}

[[nodiscard]] bool ReadCoordRing(
    ValueView arr,
    keel::i32 srsId,
    keel::Array<guikit::GeoCoord>& outRing
) {
    if (!arr.is_array()) return false;
    const ArrayView pts = arr.array_or_empty();
    outRing.clear();
    outRing.reserve(pts.size());
    for (ValueView item : pts) {
        guikit::GeoCoord pt{};
        if (!ReadCoordPair(item, srsId, pt)) return false;
        outRing.push_back(pt);
    }
    return true;
}

[[nodiscard]] bool ReadMultiLineRings(
    ValueView arr,
    keel::i32 srsId,
    keel::Array<keel::Array<guikit::GeoCoord>>& outLines
) {
    if (!arr.is_array()) return false;
    const ArrayView lines = arr.array_or_empty();
    if (lines.empty()) return true;
    keel::usize added = 0u;
    outLines.reserve(outLines.size() + lines.size());
    for (ValueView lineView : lines) {
        keel::Array<guikit::GeoCoord> line;
        if (!ReadCoordRing(lineView, srsId, line)) return false;
        if (line.size() >= 2u) {
            outLines.push_back(keel::move(line));
            ++added;
        }
    }
    return added > 0u;
}

[[nodiscard]] bool ReadPolygonRings(
    ValueView arr,
    keel::i32 srsId,
    keel::Array<GeoPolygon>& outPolys
) {
    if (!arr.is_array()) return false;
    const ArrayView rings = arr.array_or_empty();
    if (rings.empty()) return true;

    GeoPolygon poly;
    if (!ReadCoordRing(rings[0u], srsId, poly.exteriorRing)) return false;
    if (poly.exteriorRing.size() < 3u) return false;

    if (rings.size() > 1u) {
        poly.interiorRings.reserve(rings.size() - 1u);
        for (keel::usize i = 1u; i < rings.size(); ++i) {
            keel::Array<guikit::GeoCoord> hole;
            if (!ReadCoordRing(rings[i], srsId, hole)) return false;
            if (hole.size() >= 3u) {
                poly.interiorRings.push_back(keel::move(hole));
            }
        }
    }

    outPolys.push_back(keel::move(poly));
    return true;
}

[[nodiscard]] bool ReadMultiPolygonRings(
    ValueView arr,
    keel::i32 srsId,
    keel::Array<GeoPolygon>& outPolys
) {
    if (!arr.is_array()) return false;
    const ArrayView polys = arr.array_or_empty();
    if (polys.empty()) return false;
    const keel::usize before = outPolys.size();
    outPolys.reserve(before + polys.size());
    for (ValueView polyView : polys) {
        if (!polyView.is_array()) return false;
        keel::discard(ReadPolygonRings(polyView, srsId, outPolys));
    }
    return outPolys.size() > before;
}

// ============================================================================
// GeoJSON Geometry & Attribute Extraction Helpers
// ============================================================================

[[nodiscard]] AttributeValue JsonToAttributeValue(ValueView v) {
    switch (v.kind()) {
        case keel::json::Kind::Absent:
        case keel::json::Kind::Null:
            return AttributeValue(nullptr);
        case keel::json::Kind::Bool:
            return AttributeValue(v.bool_or());
        case keel::json::Kind::Int:
            return AttributeValue(v.i64_or());
        case keel::json::Kind::Uint:
            if (const auto i = v.as_i64(); i.has_value()) {
                return AttributeValue(*i);
            }
            return AttributeValue(v.f64_or());
        case keel::json::Kind::Double:
            return AttributeValue(v.f64_or());
        case keel::json::Kind::String:
            return AttributeValue(v.str_or());
        case keel::json::Kind::Array:
        case keel::json::Kind::Object:
            return AttributeValue(keel::json::to_string(v, WriteOptions::compact()));
    }
    return AttributeValue(nullptr);
}

[[nodiscard]] bool ParseGeometryObject(ValueView geomObj, keel::i32 srsId, GeoFeature& feat, bool isTopLevel = true) {
    if (!geomObj.is_object()) return false;
    const auto gTypeOpt = geomObj["type"].as_str();
    if (!gTypeOpt.has_value()) return false;
    const keel::StringRef gType = *gTypeOpt;

    if (gType == "GeometryCollection") {
        if (isTopLevel) {
            feat.type = GeometryType::GeometryCollection;
        }
        const ValueView geomsVal = geomObj["geometries"];
        if (!geomsVal.is_array()) return false;
        bool anyOk = false;
        for (ValueView subGeom : geomsVal.array_or_empty()) {
            if (ParseGeometryObject(subGeom, srsId, feat, false)) {
                anyOk = true;
            }
        }
        return anyOk;
    }

    const ValueView coordsVal = geomObj["coordinates"];
    if (!coordsVal.is_array()) return false;

    if (gType == "Point") {
        if (isTopLevel) feat.type = GeometryType::Point;
        guikit::GeoCoord pt{};
        keel::f64 optZ = keel::Limits<keel::f64>::quiet_nan();
        if (ReadCoordPair(coordsVal, srsId, pt, &optZ)) {
            feat.points.push_back(pt);
            if (!keel::is_nan(optZ) && keel::is_nan(feat.depthMeters)) {
                feat.depthMeters = keel::as<keel::f32>(optZ);
            }
            return true;
        }
        return false;
    }

    if (gType == "MultiPoint") {
        if (isTopLevel) feat.type = GeometryType::MultiPoint;
        keel::Array<guikit::GeoCoord> pts;
        if (ReadCoordRing(coordsVal, srsId, pts) && !pts.empty()) {
            feat.points.reserve(feat.points.size() + pts.size());
            for (const auto& pt : pts) {
                feat.points.push_back(pt);
            }
            return true;
        }
        return false;
    }

    if (gType == "LineString") {
        if (isTopLevel) feat.type = GeometryType::LineString;
        keel::Array<guikit::GeoCoord> line;
        if (ReadCoordRing(coordsVal, srsId, line) && line.size() >= 2u) {
            feat.lines.push_back(keel::move(line));
            return true;
        }
        return false;
    }

    if (gType == "MultiLineString") {
        if (isTopLevel) feat.type = GeometryType::MultiLineString;
        return ReadMultiLineRings(coordsVal, srsId, feat.lines);
    }

    if (gType == "Polygon") {
        if (isTopLevel) feat.type = GeometryType::Polygon;
        return ReadPolygonRings(coordsVal, srsId, feat.polygons);
    }

    if (gType == "MultiPolygon") {
        if (isTopLevel) feat.type = GeometryType::MultiPolygon;
        return ReadMultiPolygonRings(coordsVal, srsId, feat.polygons);
    }

    return false;
}

[[nodiscard]] keel::i32 DetectGeoJsonSrsId(ValueView rootObj) noexcept {
    const auto nameOpt = rootObj["crs"]["properties"]["name"].as_str();
    if (!nameOpt.has_value()) return 4326;

    const keel::StringRef crsName = *nameOpt;
    if (crsName.contains("3857") || crsName.contains("900913")) {
        return 3857;
    }
    if (crsName.contains("3395")) {
        return 3395;
    }
    return 4326;
}

void ParseFeatureObject(ValueView featObj, keel::i32 srsId, keel::Array<GeoFeature>& outFeatures) {
    if (!featObj.is_object()) return;

    GeoFeature feat;

    const ValueView idVal = featObj["id"];
    if (idVal.is_string()) {
        feat.displayId.assign(idVal.str_or());
    } else if (idVal.is_int()) {
        char buf[32]{};
        feat.displayId.assign(keel::format_i64_to(idVal.i64_or(), keel::MutStringRef(buf, sizeof(buf))));
    } else if (idVal.is_uint()) {
        char buf[32]{};
        feat.displayId.assign(keel::format_u64_to(idVal.u64_or(), keel::MutStringRef(buf, sizeof(buf))));
    } else if (idVal.is_double()) {
        char buf[64]{};
        feat.displayId.assign(keel::format_f64_to(idVal.f64_or(), keel::MutStringRef(buf, sizeof(buf))));
    }

    if (const auto propsOpt = featObj["properties"].as_object(); propsOpt.has_value()) {
        const ObjectView props = *propsOpt;
        feat.properties.reserve(props.size());
        for (MemberView kv : props) {
            if (kv.value.is_null()) continue;
            feat.properties.push_back(GeoProperty{
                keel::String::from(kv.key),
                JsonToAttributeValue(kv.value)
            });
        }
    }

    if (ParseGeometryObject(featObj["geometry"], srsId, feat, true)) {
        outFeatures.push_back(keel::move(feat));
    }
}

// ============================================================================
// Compact Coordinate Ring Serialization via keel::json::Writer
// ============================================================================

void WriteCoordPair(Writer& w, guikit::GeoCoord pt) {
    w.begin_array();
    w.double_value(pt.lon);
    w.double_value(pt.lat);
    w.end_array();
}

void WriteCoordRing(Writer& w, keel::ArrayRef<guikit::GeoCoord> ring, bool closeRing) {
    w.begin_array();
    for (keel::usize i = 0u; i < ring.size(); ++i) {
        WriteCoordPair(w, ring[i]);
    }
    if (closeRing && !ring.empty()) {
        const auto& f = ring.front();
        const auto& b = ring.back();
        if (keel::abs(f.lon - b.lon) > 1e-12 || keel::abs(f.lat - b.lat) > 1e-12) {
            WriteCoordPair(w, f);
        }
    }
    w.end_array();
}

void WritePolygonCoords(Writer& w, const GeoPolygon& poly) {
    w.begin_array();
    WriteCoordRing(w, poly.exteriorRing, true);
    for (const auto& hole : poly.interiorRings) {
        WriteCoordRing(w, hole, true);
    }
    w.end_array();
}

void WriteFeatureGeometryJson(Writer& outerWriter, const GeoFeature& feat, keel::String& scratchGeom) {
    scratchGeom.clear();
    Writer gw(scratchGeom, WriteOptions::compact());

    if (!feat.polygons.empty()) {
        gw.begin_object();
        if (feat.polygons.size() == 1u && feat.type != GeometryType::MultiPolygon) {
            gw.field("type", "Polygon");
            gw.key("coordinates");
            WritePolygonCoords(gw, feat.polygons[0u]);
        } else {
            gw.field("type", "MultiPolygon");
            gw.key("coordinates");
            gw.begin_array();
            for (const auto& poly : feat.polygons) {
                WritePolygonCoords(gw, poly);
            }
            gw.end_array();
        }
        gw.end_object();
    } else if (!feat.lines.empty()) {
        gw.begin_object();
        if (feat.lines.size() == 1u && feat.type != GeometryType::MultiLineString) {
            gw.field("type", "LineString");
            gw.key("coordinates");
            WriteCoordRing(gw, feat.lines[0u], false);
        } else {
            gw.field("type", "MultiLineString");
            gw.key("coordinates");
            gw.begin_array();
            for (const auto& line : feat.lines) {
                WriteCoordRing(gw, line, false);
            }
            gw.end_array();
        }
        gw.end_object();
    } else if (!feat.points.empty()) {
        gw.begin_object();
        if (feat.points.size() == 1u && feat.type != GeometryType::MultiPoint) {
            gw.field("type", "Point");
            gw.key("coordinates");
            gw.begin_array();
            gw.double_value(feat.points[0u].lon);
            gw.double_value(feat.points[0u].lat);
            if (feat.HasDepth()) {
                gw.float_value(feat.depthMeters);
            }
            gw.end_array();
        } else {
            gw.field("type", "MultiPoint");
            gw.key("coordinates");
            WriteCoordRing(gw, feat.points, false);
        }
        gw.end_object();
    } else {
        gw.null_value();
    }
    gw.finish();

    outerWriter.key("geometry");
    outerWriter.raw_json(scratchGeom.as_ref());
}

// ============================================================================
// Cartographic Layer Ordering & Default S-52 Styling
// ============================================================================

[[nodiscard]] keel::i32 CartographicSortRank(ChartFeatureClass cls) noexcept {
    switch (cls) {
        case ChartFeatureClass::CoverageMask:       return 5;
        case ChartFeatureClass::DepthArea:          return 10;
        case ChartFeatureClass::SeabedOrMarineArea: return 20;
        case ChartFeatureClass::FairwayArea:        return 25;
        case ChartFeatureClass::LandArea:           return 30;
        case ChartFeatureClass::BuiltUpOrStructure: return 40;
        case ChartFeatureClass::SubmarineCablePipe: return 50;
        case ChartFeatureClass::DepthContour:       return 55;
        case ChartFeatureClass::Coastline:          return 60;
        case ChartFeatureClass::NavigationLine:     return 65;
        case ChartFeatureClass::Generic:            return 70;
        case ChartFeatureClass::Sounding:           return 80;
        case ChartFeatureClass::UnderwaterHazard:   return 85;
        case ChartFeatureClass::BuoyOrBeacon:       return 90;
        case ChartFeatureClass::TextLabel:          return 95;
    }
    return 70;
}

[[nodiscard]] LayerStyle DefaultStyleForChartClass(ChartFeatureClass cls, keel::usize idx) noexcept {
    LayerStyle s{};
    s.primaryColor = SrsTransform::DefaultLayerColor(idx);
    switch (cls) {
        case ChartFeatureClass::DepthArea:
            s.primaryColor = guikit::Color(56, 189, 248, 255);
            s.fillOpacity = 1.0f;
            s.renderStroke = false;
            s.showLabels = false;
            break;
        case ChartFeatureClass::LandArea:
            s.primaryColor = guikit::Color(214, 197, 152, 255);
            s.fillOpacity = 1.0f;
            s.strokeWidthPx = 1.4f;
            break;
        case ChartFeatureClass::Coastline:
            s.primaryColor = guikit::Color(92, 76, 52, 255);
            s.renderFill = false;
            s.strokeWidthPx = 2.0f;
            break;
        case ChartFeatureClass::DepthContour:
            s.primaryColor = guikit::Color(14, 116, 144, 255);
            s.renderFill = false;
            s.strokeWidthPx = 1.2f;
            break;
        case ChartFeatureClass::Sounding:
            s.primaryColor = guikit::Color(3, 105, 161, 255);
            s.pointRadiusPx = 3.5f;
            break;
        case ChartFeatureClass::BuoyOrBeacon:
            s.primaryColor = guikit::Color(232, 121, 249, 255);
            s.pointRadiusPx = 6.5f;
            s.renderAsSeamark = true;
            break;
        case ChartFeatureClass::UnderwaterHazard:
            s.primaryColor = guikit::Color(239, 68, 68, 255);
            s.pointRadiusPx = 6.0f;
            s.renderAsSeamark = true;
            break;
        default:
            break;
    }
    return s;
}

[[nodiscard]] bool TryReadTextFromAssetsOrDisk(
    keel::StringRef filePath,
    keel::String& outContent,
    keel::String& outResolvedPath,
    keel::String& outError
) {
    if (filePath.empty()) {
        outError.assign("Empty file path");
        return false;
    }

    RegisterEmbeddedAssets();

    // 1. Check embedded assets first (Native + WebAssembly)
    if (auto asset = guikit::Assets::Find(filePath); asset && !asset->Empty()) {
        outContent = keel::String::from(asset->AsStringView());
        outResolvedPath = guikit::Assets::NormalizePath(filePath);
        return true;
    }

    // 2. Check disk (direct path first, then relative parent prefixes for demo working directories)
    const char* prefixes[] = {"", "../", "../../", "../../../"};
    for (const char* prefix : prefixes) {
        keel::String candidate = keel::String::from(prefix);
        candidate.append(filePath);
        auto res = keel::fs_read_text(candidate.as_ref());
        if (!res.is_ok()) continue;
        outContent = keel::move(res.value());
        outResolvedPath = keel::move(candidate);
        return true;
    }

    outError = keel::format("Cannot open GeoJSON file: {}", filePath);
    return false;
}

} // namespace

GeoJsonResult GeoJsonIO::ParseFromString(keel::StringRef jsonText, keel::StringRef defaultLayerName) {
    GeoJsonResult res;
    if (jsonText.trim().empty()) {
        res.error.assign("Empty JSON document");
        return res;
    }

    auto docRes = keel::json::parse(jsonText, ParseOptions::jsonc());
    if (docRes.is_err()) {
        const auto diag = docRes.error().format();
        res.error = keel::format("JSON parse error ({})", diag);
        return res;
    }

    const ValueView root = docRes->root();
    if (!root.is_object()) {
        res.error.assign("GeoJSON root must be a JSON object");
        return res;
    }

    res.layer.name.assign(defaultLayerName);
    res.layer.format.assign("GeoJSON");
    res.layer.srsId = DetectGeoJsonSrsId(root);

    if (const auto docName = root["name"].as_str(); docName.has_value() && !docName->empty()) {
        res.layer.name.assign(*docName);
    }

    const auto rootTypeOpt = root["type"].as_str();
    if (!rootTypeOpt.has_value()) {
        res.error.assign("Missing 'type' property on GeoJSON root object");
        return res;
    }

    const keel::StringRef rootType = *rootTypeOpt;
    if (rootType == "FeatureCollection") {
        const ValueView featsVal = root["features"];
        if (!featsVal.is_array()) {
            res.error.assign("FeatureCollection is missing 'features' array");
            return res;
        }
        const ArrayView feats = featsVal.array_or_empty();
        res.layer.features.reserve(feats.size());
        for (ValueView featVal : feats) {
            ParseFeatureObject(featVal, res.layer.srsId, res.layer.features);
        }
    } else if (rootType == "Feature") {
        ParseFeatureObject(root, res.layer.srsId, res.layer.features);
    } else {
        GeoFeature singleFeat;
        if (ParseGeometryObject(root, res.layer.srsId, singleFeat, true)) {
            res.layer.features.push_back(keel::move(singleFeat));
        } else {
            res.error = keel::format("Unsupported or empty GeoJSON root type '{}'", rootType);
            return res;
        }
    }

    res.layer.FinalizeLayer(1u);
    res.ok = true;
    return res;
}

GeoJsonResult GeoJsonIO::LoadFromFile(keel::StringRef filePath) {
    GeoJsonResult res;
    keel::String content;
    keel::String resolvedPath;
    if (!TryReadTextFromAssetsOrDisk(filePath, content, resolvedPath, res.error)) {
        return res;
    }

    const keel::StringRef stemRef = keel::path_stem(filePath);
    const keel::StringRef stem = stemRef.empty() ? keel::StringRef("GeoJSON Layer") : stemRef;

    res = ParseFromString(content.as_ref(), stem);
    res.layer.sourcePath = keel::move(resolvedPath);
    return res;
}

GeoJsonLoadResult GeoJsonIO::ParseThematicLayersFromString(
    keel::StringRef jsonText,
    keel::StringRef defaultLayerName,
    bool splitByThematicClass
) {
    GeoJsonLoadResult res{};
    GeoJsonResult singleRes = ParseFromString(jsonText, defaultLayerName);
    if (!singleRes.ok) {
        res.errorMessage = keel::move(singleRes.error);
        return res;
    }

    if (singleRes.layer.features.empty()) {
        res.errorMessage.assign("No valid geographic features found in GeoJSON");
        return res;
    }

    if (!splitByThematicClass) {
        singleRes.layer.style = DefaultStyleForChartClass(singleRes.layer.dominantChartClass, 0u);
        res.totalBounds = singleRes.layer.bounds;
        res.hasValidBounds = singleRes.layer.hasValidBounds;
        res.totalFeatures = singleRes.layer.features.size();
        res.totalVertices = singleRes.layer.totalVertices;
        res.layers.push_back(keel::move(singleRes.layer));
        res.ok = true;
        return res;
    }

    struct RankedLayer {
        keel::i32 rankKey = 0;
        GeoLayer layer{};
    };
    keel::Array<RankedLayer> grouped;
    for (GeoFeature& feat : singleRes.layer.features) {
        const keel::i32 key = CartographicSortRank(feat.chartClass) * 100 + keel::as<keel::i32>(feat.chartClass);
        GeoLayer* target = nullptr;
        for (auto& entry : grouped) {
            if (entry.rankKey == key) {
                target = &entry.layer;
                break;
            }
        }
        if (!target) {
            RankedLayer rl{};
            rl.rankKey = key;
            rl.layer.name.assign(ChartFeatureClassToString(feat.chartClass));
            rl.layer.format.assign("GeoJSON");
            rl.layer.srsId = singleRes.layer.srsId;
            rl.layer.dominantChartClass = feat.chartClass;
            grouped.push_back(keel::move(rl));
            target = &grouped.back().layer;
        }
        target->features.push_back(keel::move(feat));
    }

    keel::sort(grouped, [](const RankedLayer& a, const RankedLayer& b) noexcept { return a.rankKey < b.rankKey; });

    keel::u64 nextLayerUid = 1u;
    keel::usize styleIdx = 0u;
    for (auto& entry : grouped) {
        auto& layer = entry.layer;
        layer.style = DefaultStyleForChartClass(layer.dominantChartClass, styleIdx++);
        layer.FinalizeLayer(nextLayerUid++);
        if (layer.hasValidBounds) {
            SrsTransform::UnionBounds(res.totalBounds, res.hasValidBounds, layer.bounds);
        }
        res.totalFeatures += layer.features.size();
        res.totalVertices += layer.totalVertices;
        res.layers.push_back(keel::move(layer));
    }

    res.ok = true;
    return res;
}

GeoJsonLoadResult GeoJsonIO::LoadThematicLayersFromFile(
    keel::StringRef filePath,
    bool splitByThematicClass
) {
    GeoJsonLoadResult res{};
    keel::String content;
    keel::String resolvedPath;
    if (!TryReadTextFromAssetsOrDisk(filePath, content, resolvedPath, res.errorMessage)) {
        return res;
    }

    const keel::StringRef stemRef = keel::path_stem(filePath);
    const keel::StringRef stem = stemRef.empty() ? keel::StringRef("GeoJSON Layer") : stemRef;

    res = ParseThematicLayersFromString(content.as_ref(), stem, splitByThematicClass);
    for (auto& layer : res.layers) {
        layer.sourcePath.assign(resolvedPath.as_ref());
    }
    return res;
}

keel::String GeoJsonIO::SerializeLayer(const GeoLayer& layer, bool prettyPrint) {
    keel::String out = keel::String::with_capacity(layer.features.size() * 256u + 128u);
    WriteOptions opts = prettyPrint ? WriteOptions::pretty_print(2u) : WriteOptions::compact();
    opts.trailing_newline = prettyPrint;
    Writer w(out, opts);

    keel::String scratchGeom;
    scratchGeom.reserve(512u);

    w.begin_object();
    w.field("type", "FeatureCollection");
    w.field("name", layer.name.as_ref());
    w.key("features");
    w.begin_array();

    for (const GeoFeature& feat : layer.features) {
        keel::discard(feat.EnsureGeometryLoaded());
        keel::discard(feat.EnsurePropertiesLoaded());

        w.begin_object();
        w.field("type", "Feature");
        if (!feat.displayId.empty()) {
            w.field("id", feat.displayId.as_ref());
        }

        w.key("properties");
        w.begin_object();
        for (const auto& [k, v] : feat.properties) {
            w.key(k.as_ref());
            switch (v.kind()) {
                case AttributeValue::Kind::Null:
                    w.null_value();
                    break;
                case AttributeValue::Kind::Bool:
                    w.bool_value(v.as_bool());
                    break;
                case AttributeValue::Kind::Int:
                    w.int_value(v.as_int());
                    break;
                case AttributeValue::Kind::Double:
                    w.double_value(v.as_double());
                    break;
                case AttributeValue::Kind::String:
                    w.string_value(v.as_string());
                    break;
            }
        }
        w.end_object();

        WriteFeatureGeometryJson(w, feat, scratchGeom);
        w.end_object();
    }

    w.end_array();
    w.end_object();
    w.finish();
    return out;
}

bool GeoJsonIO::SaveToFile(const GeoLayer& layer, keel::StringRef filePath, keel::StringSink outError) {
    const keel::String json = SerializeLayer(layer, true);
    const keel::Error err = keel::fs_write_text_atomic(filePath, json.as_ref());
    if (err.is_err()) {
        if (outError) {
            const keel::String msg = keel::format("Cannot write GeoJSON file '{}' ({})", filePath, keel::error_message(err));
            outError.assign(msg.as_ref());
        }
        return false;
    }
    return true;
}

keel::Array<GeoLayer> GeoJsonIO::BuildDefaultHydrographicChart() {
    auto loaded = LoadThematicLayersFromFile("assets/geo/demo_bay.geojson", true);
    if (loaded.ok && !loaded.layers.empty()) {
        return keel::move(loaded.layers);
    }
    return {};
}

} // namespace guikit::geo
