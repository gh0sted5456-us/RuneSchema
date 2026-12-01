"""WorldBuilder RuneSchema Export Plugin (order = 10).

Drop-in bridge module for AstralWorldBuilder (copy to bridge/plugins/runeschema_plugin.py).
Matches RuneSchema 0.9.0.9+ (experimental):
  - regions/*.regions.jsonc (with optional per-region RegionBridge overrides)
  - Cooked UE 5.6 UDataTable (/Script/GameplayTags.GameplayTagTableRow)
    at /Game/Mods/<ModId>/RuneSchema/DT_<WorldId>_RuneSchemaConfig
    declared in mod.json via "cookedConfigTable"
  - Dual exportFormat: "rawJson" | "cookedPak" | "both"
  - Loose files always override matching cooked IDs at runtime in RuneSchema.
"""
from __future__ import annotations

import json
import math
import re
import shutil
from pathlib import Path
from typing import Any

PLUGIN_ID = "runeSchema"
PLUGIN_LABEL = "RuneSchema"
PLUGIN_ORDER = 10
MINIMUM_RUNESCHEMA_VERSION = "0.9.0.9"
DEFAULT_WORLD_PATH = "/Game/Maps/World/L_World.L_World"
MAP_LIMIT_CM = 10_000_000.0
MIN_SIZE_CM = 1_000.0
MAX_SIZE_CM = 2_000_000.0

VALID_EXPORT_FORMATS = ("rawJson", "cookedPak", "both")
VALID_BOUNDS_MODES = ("playerFollowing", "regionBounds")
VALID_WEATHER_PROFILES = ("dynamic", "clear", "overcast", "rain", "storm", "snow")

_ID_RE = re.compile(r"^[A-Za-z0-9_.-]{1,64}$")
_MOD_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")
_TAG_RE = re.compile(r"^[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)*$")
_OBJ_PATH_RE = re.compile(r"^/(?!.*\.\.)[^\x00-\x20\x7f\\]+$")
_IMG_REL_RE = re.compile(r"(?i)\.png$")

SKY_WEATHER_TO_PROFILE = {
    "clear": "clear",
    "overcast": "overcast",
    "rain": "rain",
    "storm": "storm",
    "snow": "snow",
}


def sanitize_id(text: str, fallback: str = "WorldRegion", max_len: int = 48) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9_]+", "_", str(text or "")).strip("_")[:max_len]
    return cleaned or fallback


def signed_area_2d(points: list[list[float]]) -> float:
    """Return 2x signed area of a 2D polygon in Unreal XY coordinates."""
    n = len(points)
    if n < 3:
        return 0.0
    area2 = 0.0
    for i in range(n):
        x1, y1 = float(points[i][0]), float(points[i][1])
        x2, y2 = float(points[(i + 1) % n][0]), float(points[(i + 1) % n][1])
        area2 += x1 * y2 - x2 * y1
    return area2


def ensure_negative_signed_area(points: list[list[float]]) -> list[list[float]]:
    """Enforce vanilla BP_MapRegion negative 2D signed-area winding."""
    pts = [[float(p[0]), float(p[1])] for p in points]
    if len(pts) >= 3 and signed_area_2d(pts) > 0.0:
        pts.reverse()
    return pts


def corners_negative_winding(min_xy: list[float], max_xy: list[float]) -> list[list[float]]:
    x0, y0 = float(min_xy[0]), float(min_xy[1])
    x1, y1 = float(max_xy[0]), float(max_xy[1])
    return ensure_negative_signed_area([[x0, y0], [x1, y0], [x1, y1], [x0, y1]])


def is_far_location(x: float, y: float) -> bool:
    return x < -450_000.0 or x > 350_000.0 or y < -250_000.0 or y > 280_000.0


def _auto_bounds_from_world(world: dict[str, Any]) -> tuple[list[float], list[float], float, float]:
    slot = world.get("slot") or {}
    ox = float(slot.get("x", 0.0))
    oy = float(slot.get("y", 0.0))
    oz = float(slot.get("z", 0.0))

    boxes = (world.get("enclosure") or {}).get("boxes") or []
    if boxes:
        min_x = min(float(b["min"][0]) for b in boxes) + ox
        min_y = min(float(b["min"][1]) for b in boxes) + oy
        min_z = min(float(b["min"][2]) for b in boxes) + oz
        max_x = max(float(b["max"][0]) for b in boxes) + ox
        max_y = max(float(b["max"][1]) for b in boxes) + oy
        max_z = max(float(b["max"][2]) for b in boxes) + oz
    else:
        terrain = world.get("terrain") or {}
        size_m = terrain.get("sizeM") or (world.get("base") or {}).get("sizeM") or [400, 400]
        half_x = max(500.0, float(size_m[0]) * 50.0)
        half_y = max(500.0, float(size_m[1]) * 50.0)
        min_x, max_x = ox - half_x, ox + half_x
        min_y, max_y = oy - half_y, oy + half_y
        min_z, max_z = oz - 10_000.0, oz + 20_000.0

    # Ensure minimum 1000 cm span on both X and Y.
    if max_x - min_x < MIN_SIZE_CM:
        cx = 0.5 * (min_x + max_x)
        min_x, max_x = cx - 500.0, cx + 500.0
    if max_y - min_y < MIN_SIZE_CM:
        cy = 0.5 * (min_y + max_y)
        min_y, max_y = cy - 500.0, cy + 500.0
    if max_z <= min_z:
        max_z = min_z + 10_000.0

    return [min_x, min_y], [max_x, max_y], min_z, max_z


def default_settings(world: dict[str, Any]) -> dict[str, Any]:
    """Synthesize default plugins.runeSchema settings from any world.json."""
    world_id = sanitize_id(world.get("id", "CustomWorld"))
    mod_id = f"AstralWorld{world_id}"
    title = str(world.get("title") or world_id)[:64]
    slot = world.get("slot") or {}
    ox = float(slot.get("x", 0.0))
    oy = float(slot.get("y", 0.0))
    oz = float(slot.get("z", 0.0))
    min_xy, max_xy, min_z, max_z = _auto_bounds_from_world(world)

    arrival_local = (world.get("arrival") or {}).get("at") or (world.get("gate") or {}).get("at") or [0.0, 0.0, 200.0]
    landing = [ox + float(arrival_local[0]), oy + float(arrival_local[1]), oz + float(arrival_local[2])]
    # Clamp bounds outward so auto-derived LandingLocation is guaranteed inside [Min, Max] and [MinZ, MaxZ].
    min_xy = [min(min_xy[0], landing[0] - 500.0), min(min_xy[1], landing[1] - 500.0)]
    max_xy = [max(max_xy[0], landing[0] + 500.0), max(max_xy[1], landing[1] + 500.0)]
    min_z = min(min_z, landing[2] - 500.0)
    max_z = max(max_z, landing[2] + 500.0)

    far = is_far_location(0.5 * (min_xy[0] + max_xy[0]), 0.5 * (min_xy[1] + max_xy[1]))
    sky_weather = str((world.get("sky") or {}).get("weather") or "").lower()
    weather_profile = SKY_WEATHER_TO_PROFILE.get(sky_weather, "dynamic")

    return {
        "enabled": True,
        "exportFormat": "rawJson",
        "modId": mod_id,
        "contentRoot": f"/Game/Mods/{mod_id}",
        "minimumRuneSchemaVersion": MINIMUM_RUNESCHEMA_VERSION,
        "requireRegionBridge": True,
        "region": {
            "enabled": True,
            "id": world_id,
            "title": title,
            "group": "Astral Realms" if far else "Custom Worlds",
            "regionTag": f"Location.Region.{mod_id}.{world_id}",
            "description": f"{title} exported by WorldBuilder.",
            "world": DEFAULT_WORLD_PATH,
            "powerLevel": 1,
            "overview": not far,
            "spawnNativeRegion": True,
            "showBanner": True,
            "bannerOnEveryEntry": True,
            "bannerCooldownSeconds": 5,
            "enableFarSystems": True,
            "boundsMode": "autoTerrain",
            "min": min_xy,
            "max": max_xy,
            "minZ": min_z,
            "maxZ": max_z,
            "landingLocation": landing,
            "polygon": corners_negative_winding(min_xy, max_xy),
            "exportMapImage": True,
            "cookMapTexture": False,
            "markers": [],
        },
        "regionBridge": {
            "navMesh": {
                "enabled": True,
                "boundsMode": "playerFollowing",
                "genRadiusCm": 9500,
                "remRadiusCm": 12500,
                "hysteresisM": 45,
            },
            "weather": {
                "enabled": True,
                "syncFromWorldSky": True,
                "profile": weather_profile,
                "fallbackWeatherTag": "",
            },
            "utilityMagic": {"enabled": True},
            "groundSafety": {"enabled": True, "traceUpCm": 500, "traceDownCm": 1500},
            "eventOverlap": {"enabled": True},
            "building": {"allowBuilding": True},
        },
        "spawns": {
            "exportNativeBuildings": True,
            "exportActors": True,
            "exportAiSpawns": True,
        },
        "rawPatches": [],
    }


def _deep_merge(base: dict[str, Any], override: dict[str, Any]) -> dict[str, Any]:
    out = dict(base)
    for k, v in (override or {}).items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = _deep_merge(out[k], v)
        elif v is not None:
            out[k] = v
    return out


def resolve_settings(world: dict[str, Any], override: dict[str, Any] | None = None) -> dict[str, Any]:
    """Merge synthesized defaults with world.plugins.runeSchema (and optional explicit override)."""
    merged = default_settings(world)
    world_rs = (world.get("plugins") or {}).get("runeSchema")
    if isinstance(world_rs, dict):
        merged = _deep_merge(merged, world_rs)
    if isinstance(override, dict):
        merged = _deep_merge(merged, override)
    # Sync weather profile from world.sky.weather when syncFromWorldSky is enabled.
    weather_cfg = merged.get("regionBridge", {}).get("weather", {})
    if weather_cfg.get("syncFromWorldSky"):
        sky_weather = str((world.get("sky") or {}).get("weather") or "").lower()
        if sky_weather in SKY_WEATHER_TO_PROFILE:
            weather_cfg["profile"] = SKY_WEATHER_TO_PROFILE[sky_weather]
    return merged


def _build_region_bridge_payload(settings: dict[str, Any]) -> dict[str, Any]:
    rb = settings.get("regionBridge") or {}
    nm = rb.get("navMesh") or {}
    w = rb.get("weather") or {}
    um = rb.get("utilityMagic") or {}
    gs = rb.get("groundSafety") or {}
    eo = rb.get("eventOverlap") or {}
    bld = rb.get("building") or {}

    weather_out: dict[str, Any] = {"Enabled": bool(w.get("enabled", True))}
    profile = str(w.get("profile") or "").strip()
    if profile:
        weather_out["Profile"] = profile
    fallback_tag = str(w.get("fallbackWeatherTag") or "").strip()
    if fallback_tag:
        weather_out["FallbackWeatherTag"] = fallback_tag

    return {
        "NavMesh": {
            "Enabled": bool(nm.get("enabled", True)),
            "BoundsMode": str(nm.get("boundsMode") or "playerFollowing"),
            "GenRadiusCm": float(nm.get("genRadiusCm", 9500)),
            "RemRadiusCm": max(float(nm.get("remRadiusCm", 12500)), float(nm.get("genRadiusCm", 9500))),
            "HysteresisM": float(nm.get("hysteresisM", 45)),
        },
        "Weather": weather_out,
        "UtilityMagic": {"Enabled": bool(um.get("enabled", True))},
        "GroundSafety": {
            "Enabled": bool(gs.get("enabled", True)),
            "TraceUpCm": float(gs.get("traceUpCm", 500)),
            "TraceDownCm": float(gs.get("traceDownCm", 1500)),
        },
        "EventOverlap": {"Enabled": bool(eo.get("enabled", True))},
        "AllowBuilding": bool(bld.get("allowBuilding", True)),
    }


def validate(
    world: dict[str, Any],
    settings: dict[str, Any] | None = None,
    env: dict[str, Any] | None = None,
) -> dict[str, list[str]]:
    """Pre-export validation matching RuneSchema MapAreas.h + RegionDefinitions.h + CookedWorldConfig.h."""
    cfg = resolve_settings(world, settings)
    errors: list[str] = []
    warnings: list[str] = []

    if not cfg.get("enabled", True):
        return {"errors": errors, "warnings": warnings}

    fmt = cfg.get("exportFormat", "rawJson")
    if fmt not in VALID_EXPORT_FORMATS:
        errors.append(f"exportFormat must be one of {VALID_EXPORT_FORMATS}, got {fmt!r}")

    mod_id = str(cfg.get("modId") or "")
    if not _MOD_RE.match(mod_id):
        errors.append(f"modId {mod_id!r} must match ^[A-Za-z0-9_-]{{1,64}}$")

    content_root = str(cfg.get("contentRoot") or "")
    if not _OBJ_PATH_RE.match(content_root):
        errors.append(f"contentRoot {content_root!r} must be a valid Unreal content path starting with '/'")

    reg = cfg.get("region") or {}
    if reg.get("enabled", True):
        rid = str(reg.get("id") or "")
        if not _ID_RE.match(rid):
            errors.append(f"region.id {rid!r} must be 1-64 chars in [A-Za-z0-9_.-]")

        title = str(reg.get("title") or "")
        if not (1 <= len(title) <= 64):
            errors.append("region.title must be 1-64 characters")

        rtag = str(reg.get("regionTag") or "")
        if rtag and (len(rtag) > 128 or not _TAG_RE.match(rtag)):
            errors.append(f"region.regionTag {rtag!r} must be a dotted GameplayTag <= 128 chars")

        world_path = str(reg.get("world") or DEFAULT_WORLD_PATH)
        if not world_path.startswith("/") or len(world_path) > 256:
            errors.append(f"region.world {world_path!r} must start with '/' and be <= 256 chars")

        min_xy = reg.get("min")
        max_xy = reg.get("max")
        if not (isinstance(min_xy, list) and len(min_xy) == 2 and isinstance(max_xy, list) and len(max_xy) == 2):
            errors.append("region.min and region.max must be [X, Y] arrays")
        else:
            x0, y0 = min(float(min_xy[0]), float(max_xy[0])), min(float(min_xy[1]), float(max_xy[1]))
            x1, y1 = max(float(min_xy[0]), float(max_xy[0])), max(float(min_xy[1]), float(max_xy[1]))
            if any(not math.isfinite(v) or abs(v) > MAP_LIMIT_CM for v in (x0, y0, x1, y1)):
                errors.append("region.min/max coordinates must be finite and within +-10,000,000 cm")
            if (x1 - x0) < MIN_SIZE_CM or (y1 - y0) < MIN_SIZE_CM:
                errors.append("region span must be at least 1,000 cm on both X and Y")
            if (x1 - x0) > MAX_SIZE_CM or (y1 - y0) > MAX_SIZE_CM:
                errors.append("region span cannot exceed 2,000,000 cm (20 km) on either axis")

            min_z = float(reg.get("minZ", -90_000.0))
            max_z = float(reg.get("maxZ", 90_000.0))
            if not (min_z < max_z):
                errors.append("region.minZ must be strictly less than region.maxZ")

            landing = reg.get("landingLocation")
            if landing is not None:
                if not (isinstance(landing, list) and len(landing) == 3):
                    errors.append("region.landingLocation must be [X, Y, Z]")
                else:
                    lx, ly, lz = float(landing[0]), float(landing[1]), float(landing[2])
                    if not (x0 <= lx <= x1 and y0 <= ly <= y1 and min_z <= lz <= max_z):
                        errors.append(
                            "region.landingLocation lies outside [Min, Max] / [MinZ, MaxZ]; "
                            "RuneSchema MapAreas::ParseArea rejects out-of-bounds LandingLocation"
                        )

        poly = reg.get("polygon")
        if poly is not None:
            if not isinstance(poly, list) or not (3 <= len(poly) <= 256):
                errors.append("region.polygon must contain 3..256 [X, Y] points")
            elif signed_area_2d(poly) > 0.0:
                warnings.append("region.polygon has positive 2D signed area; exporter will reverse to vanilla negative winding")

        power = reg.get("powerLevel", 1)
        if not isinstance(power, int) or not (0 <= power <= 999):
            errors.append("region.powerLevel must be an integer 0..999")

        cooldown = float(reg.get("bannerCooldownSeconds", 0))
        if not (0.0 <= cooldown <= 86400.0):
            errors.append("region.bannerCooldownSeconds must be 0..86400")

        for tag_field in ("weatherTag",):
            tval = str(reg.get(tag_field) or "")
            if tval and (len(tval) > 128 or not _TAG_RE.match(tval)):
                errors.append(f"region.{tag_field} {tval!r} must be a valid GameplayTag")

        wtype = str(reg.get("weatherType") or "")
        if wtype and not _ID_RE.match(wtype):
            errors.append(f"region.weatherType {wtype!r} must be a valid EWeatherType name")

        markers = reg.get("markers") or []
        if len(markers) > 1024:
            errors.append("region.markers exceeds RuneSchema limit of 1024 per owner")
        seen_marker_ids: set[str] = set()
        for m in markers:
            mid = str(m.get("id") or m.get("Id") or "")
            if not _ID_RE.match(mid):
                errors.append(f"Marker id {mid!r} is invalid")
            elif mid in seen_marker_ids:
                errors.append(f"Duplicate marker id {mid!r}")
            else:
                seen_marker_ids.add(mid)
            loc = m.get("location") or m.get("Location")
            if not (isinstance(loc, list) and len(loc) in (2, 3)):
                errors.append(f"Marker {mid!r} location must be [X, Y] or [X, Y, Z]")

    rb = cfg.get("regionBridge") or {}
    nm = rb.get("navMesh") or {}
    bmode = nm.get("boundsMode", "playerFollowing")
    if bmode not in VALID_BOUNDS_MODES:
        errors.append(f"regionBridge.navMesh.boundsMode must be in {VALID_BOUNDS_MODES}")
    gen_r = float(nm.get("genRadiusCm", 9500))
    rem_r = float(nm.get("remRadiusCm", 12500))
    if not (1000.0 <= gen_r <= 100_000.0) or not (1000.0 <= rem_r <= 150_000.0):
        errors.append("regionBridge.navMesh genRadiusCm/remRadiusCm out of bounds")
    hyst = float(nm.get("hysteresisM", 45))
    if not (5.0 <= hyst <= 500.0):
        errors.append("regionBridge.navMesh.hysteresisM must be 5..500")

    wprof = (rb.get("weather") or {}).get("profile")
    if wprof and wprof not in VALID_WEATHER_PROFILES:
        errors.append(f"regionBridge.weather.profile must be in {VALID_WEATHER_PROFILES}")
    ftag = str((rb.get("weather") or {}).get("fallbackWeatherTag") or "")
    if ftag and (len(ftag) > 128 or not _TAG_RE.match(ftag)):
        errors.append("regionBridge.weather.fallbackWeatherTag must be a valid GameplayTag")

    gs = rb.get("groundSafety") or {}
    if not (50.0 <= float(gs.get("traceUpCm", 500)) <= 50_000.0):
        errors.append("regionBridge.groundSafety.traceUpCm must be 50..50000")
    if not (100.0 <= float(gs.get("traceDownCm", 1500)) <= 100_000.0):
        errors.append("regionBridge.groundSafety.traceDownCm must be 100..100000")

    if env and env.get("runeSchemaDir"):
        rs_dir = Path(env["runeSchemaDir"])
        if not (rs_dir / "dlls" / "main.dll").is_file():
            errors.append(f"RuneSchema main.dll not found under {rs_dir}")
        if cfg.get("requireRegionBridge", True):
            rb_manifest = rs_dir / "plugins" / "RuneSchema.RegionBridge" / "plugin.json"
            if not rb_manifest.is_file():
                warnings.append("RuneSchema.RegionBridge plugin not detected; region will fall back to polling")

    return {"errors": errors, "warnings": warnings}


def build_region_document(
    world: dict[str, Any],
    settings: dict[str, Any] | None = None,
    extra_markers: list[dict[str, Any]] | None = None,
    include_region_bridge: bool = True,
) -> dict[str, Any]:
    """Build a schema-valid RuneSchema /regions/*.regions.jsonc object."""
    cfg = resolve_settings(world, settings)
    reg = cfg.get("region") or {}
    if not cfg.get("enabled", True) or not reg.get("enabled", True):
        return {}

    mod_id = str(cfg["modId"])
    content_root = str(cfg["contentRoot"]).rstrip("/")
    region_id = str(reg["id"])
    min_xy = [float(reg["min"][0]), float(reg["min"][1])]
    max_xy = [float(reg["max"][0]), float(reg["max"][1])]
    norm_min = [min(min_xy[0], max_xy[0]), min(min_xy[1], max_xy[1])]
    norm_max = [max(min_xy[0], max_xy[0]), max(min_xy[1], max_xy[1])]

    raw_poly = reg.get("polygon")
    polygon = (
        ensure_negative_signed_area(raw_poly)
        if isinstance(raw_poly, list) and len(raw_poly) >= 3
        else corners_negative_winding(norm_min, norm_max)
    )

    markers_out: list[dict[str, Any]] = []
    seen_ids: set[str] = set()
    for raw_m in list(reg.get("markers") or []) + list(extra_markers or []):
        mid = str(raw_m.get("Id") or raw_m.get("id") or "")
        if not mid or mid in seen_ids:
            continue
        seen_ids.add(mid)
        entry: dict[str, Any] = {
            "Id": mid,
            "Location": [float(v) for v in (raw_m.get("Location") or raw_m.get("location"))],
        }
        label = raw_m.get("Label") or raw_m.get("label")
        if label:
            entry["Label"] = str(label)[:96]
        kind = raw_m.get("Kind") or raw_m.get("kind")
        if kind:
            entry["Kind"] = str(kind)[:32]
        mworld = raw_m.get("World") or raw_m.get("world")
        if mworld:
            entry["World"] = str(mworld)
        markers_out.append(entry)

    body: dict[str, Any] = {
        "Title": str(reg.get("title") or region_id)[:64],
        "World": str(reg.get("world") or DEFAULT_WORLD_PATH),
        "Min": norm_min,
        "Max": norm_max,
        "MinZ": float(reg.get("minZ", -90_000.0)),
        "MaxZ": float(reg.get("maxZ", 90_000.0)),
        "Overview": bool(reg.get("overview", False)),
        "PowerLevel": int(reg.get("powerLevel", 1)),
        "SpawnNativeRegion": bool(reg.get("spawnNativeRegion", True)),
        "ShowBanner": bool(reg.get("showBanner", True)),
        "BannerOnEveryEntry": bool(reg.get("bannerOnEveryEntry", True)),
        "BannerCooldownSeconds": float(reg.get("bannerCooldownSeconds", 5)),
        "EnableFarSystems": bool(reg.get("enableFarSystems", True)),
        "Polygon": polygon,
    }

    for src_key, dst_key in (
        ("group", "Group"),
        ("regionTag", "RegionTag"),
        ("weatherTag", "WeatherTag"),
        ("weatherType", "WeatherType"),
        ("description", "Description"),
        ("teleportTargetName", "TeleportTargetName"),
        ("questRegion", "QuestRegion"),
        ("journalMapRegion", "JournalMapRegion"),
    ):
        val = reg.get(src_key)
        if isinstance(val, str) and val.strip():
            body[dst_key] = val.strip()

    if reg.get("journalRegionId") is not None:
        body["JournalRegionId"] = int(reg["journalRegionId"])
    if reg.get("regionId") is not None:
        body["RegionId"] = int(reg["regionId"])
    if reg.get("landingLocation") is not None:
        body["LandingLocation"] = [float(v) for v in reg["landingLocation"]]
    if reg.get("exportMapImage", True):
        img_override = reg.get("image")
        body["Image"] = str(img_override) if img_override else f"RuneSchema/mods/{mod_id}/map/{region_id}.png"
    if reg.get("cookMapTexture"):
        tex_override = reg.get("mapTexture")
        body["MapTexture"] = (
            str(tex_override)
            if tex_override
            else f"{content_root}/Map/T_{region_id}_Atlas.T_{region_id}_Atlas"
        )
    if markers_out:
        body["Markers"] = markers_out
    if include_region_bridge:
        body["RegionBridge"] = _build_region_bridge_payload(cfg)

    return {region_id: body}


def cooked_config_table_asset_path(world: dict[str, Any], settings: dict[str, Any] | None = None) -> tuple[str, str]:
    """Return (package_path, full_object_path) for DT_<WorldId>_RuneSchemaConfig."""
    cfg = resolve_settings(world, settings)
    world_id = sanitize_id(world.get("id", "CustomWorld"))
    content_root = str(cfg["contentRoot"]).rstrip("/")
    asset_name = f"DT_{world_id}_RuneSchemaConfig"
    pkg_path = f"{content_root}/RuneSchema/{asset_name}"
    return pkg_path, f"{pkg_path}.{asset_name}"


def build_cooked_config_rows(
    world: dict[str, Any],
    settings: dict[str, Any] | None = None,
    *,
    level_path: str = "",
    extra_markers: list[dict[str, Any]] | None = None,
    ai_spawns: list[dict[str, Any]] | None = None,
    actor_spawns: list[dict[str, Any]] | None = None,
    building_spawns: list[dict[str, Any]] | dict[str, Any] | None = None,
    raw_patches: dict[str, dict[str, Any]] | None = None,
) -> list[dict[str, Any]]:
    """Build FGameplayTagTableRow JSON array for DT_<WorldId>_RuneSchemaConfig."""
    cfg = resolve_settings(world, settings)
    world_id = sanitize_id(world.get("id", "CustomWorld"))
    mod_id = str(cfg["modId"])
    slot = world.get("slot") or {}
    origin = [float(slot.get("x", 0.0)), float(slot.get("y", 0.0)), float(slot.get("z", 0.0))]

    rows: list[tuple[str, str, Any]] = [
        (
            "Meta",
            "RuneSchema.Config.Meta",
            {
                "schema": 1,
                "worldId": world_id,
                "modId": mod_id,
                "version": int(world.get("version", 1)),
                "hostMap": str((cfg.get("region") or {}).get("world") or DEFAULT_WORLD_PATH),
                "level": level_path or f"{cfg['contentRoot'].rstrip('/')}/L_{world_id}.L_{world_id}",
                "originCm": origin,
            },
        )
    ]

    region_doc = build_region_document(world, cfg, extra_markers=extra_markers, include_region_bridge=False)
    bridge_payload = _build_region_bridge_payload(cfg)
    for region_id, region_body in region_doc.items():
        rows.append((f"Region_{region_id}", f"RuneSchema.Config.Region.{region_id}", region_body))
        rows.append((f"RegionBridge_{region_id}", f"RuneSchema.Config.RegionBridge.{region_id}", bridge_payload))

    spawns_cfg = cfg.get("spawns") or {}
    if spawns_cfg.get("exportAiSpawns", True) and ai_spawns:
        rows.append(("Spawns_AI", "RuneSchema.Config.Spawns.AI", ai_spawns))
    if spawns_cfg.get("exportActors", True) and actor_spawns:
        rows.append(("Spawns_Actors", "RuneSchema.Config.Spawns.Actors", actor_spawns))
    if spawns_cfg.get("exportNativeBuildings", True) and building_spawns:
        rows.append(("Spawns_Buildings", "RuneSchema.Config.Spawns.Buildings", building_spawns))

    for patch_name, patch_obj in (raw_patches or {}).items():
        if patch_obj:
            clean_name = sanitize_id(patch_name, "Patch", 48)
            rows.append((f"RawPatch_{clean_name}", f"RuneSchema.Config.RawPatch.{clean_name}", patch_obj))

    for idx, extra_patch in enumerate(cfg.get("rawPatches") or []):
        if isinstance(extra_patch, dict) and extra_patch:
            clean_name = sanitize_id(str(extra_patch.get("name") or f"Extra{idx + 1}"), "Extra", 48)
            payload = extra_patch.get("patch") if "patch" in extra_patch else extra_patch
            if payload:
                rows.append((f"RawPatch_{clean_name}", f"RuneSchema.Config.RawPatch.{clean_name}", payload))

    return [
        {
            "Name": row_name,
            "Tag": {"TagName": tag},
            "DevComment": json.dumps(payload, separators=(",", ":"), ensure_ascii=False),
        }
        for row_name, tag, payload in rows
    ]


def cook_runeschema_config_table(
    world: dict[str, Any],
    settings: dict[str, Any] | None = None,
    *,
    level_path: str = "",
    extra_markers: list[dict[str, Any]] | None = None,
    ai_spawns: list[dict[str, Any]] | None = None,
    actor_spawns: list[dict[str, Any]] | None = None,
    building_spawns: list[dict[str, Any]] | dict[str, Any] | None = None,
    raw_patches: dict[str, dict[str, Any]] | None = None,
) -> str | None:
    """Author DT_<WorldId>_RuneSchemaConfig inside UnrealEditor-Cmd. Returns package path or None."""
    cfg = resolve_settings(world, settings)
    if not cfg.get("enabled", True) or cfg.get("exportFormat", "rawJson") not in ("cookedPak", "both"):
        return None

    import unreal  # Imported lazily so pure-Python tests run outside UnrealEditor-Cmd.

    pkg_path, _ = cooked_config_table_asset_path(world, cfg)
    folder, asset_name = pkg_path.rsplit("/", 1)
    if unreal.EditorAssetLibrary.does_asset_exist(pkg_path):
        unreal.EditorAssetLibrary.delete_asset(pkg_path)

    factory = unreal.DataTableFactory()
    factory.struct = unreal.load_object(None, "/Script/GameplayTags.GameplayTagTableRow")
    dt = unreal.AssetToolsHelpers.get_asset_tools().create_asset(asset_name, folder, unreal.DataTable, factory)
    if not dt:
        raise RuntimeError(f"Failed to create DataTable asset {pkg_path}")

    rows = build_cooked_config_rows(
        world,
        cfg,
        level_path=level_path,
        extra_markers=extra_markers,
        ai_spawns=ai_spawns,
        actor_spawns=actor_spawns,
        building_spawns=building_spawns,
        raw_patches=raw_patches,
    )
    if not unreal.DataTableFunctionLibrary.fill_data_table_from_json_string(dt, json.dumps(rows)):
        raise RuntimeError(f"Failed to populate {pkg_path} from JSON rows")
    if not unreal.EditorAssetLibrary.save_loaded_asset(dt, False):
        raise RuntimeError(f"Failed to save {pkg_path}")
    return pkg_path


def contribute_mod_json(
    mod_json: dict[str, Any],
    world: dict[str, Any],
    settings: dict[str, Any] | None = None,
) -> dict[str, Any]:
    """Populate RuneSchema fields in mod.json (mutates and returns mod_json)."""
    cfg = resolve_settings(world, settings)
    if not cfg.get("enabled", True):
        return mod_json

    mod_json.setdefault("id", cfg["modId"])
    mod_json.setdefault("name", str(world.get("title") or cfg["modId"]))
    mod_json.setdefault("version", f"0.{int(world.get('version', 1))}.0")
    mod_json.setdefault("author", str(world.get("author") or "Jonesing4Space"))
    mod_json.setdefault("requires", [])
    mod_json["contentRoot"] = cfg["contentRoot"]
    mod_json["minimumRuneSchemaVersion"] = cfg.get("minimumRuneSchemaVersion", MINIMUM_RUNESCHEMA_VERSION)

    if cfg.get("exportFormat", "rawJson") in ("cookedPak", "both"):
        _, obj_path = cooked_config_table_asset_path(world, cfg)
        mod_json["cookedConfigTable"] = obj_path
    else:
        mod_json.pop("cookedConfigTable", None)

    return mod_json


def emit_candidate_files(
    mod_root: Path,
    world: dict[str, Any],
    settings: dict[str, Any] | None = None,
    *,
    map_png_source: Path | None = None,
    extra_markers: list[dict[str, Any]] | None = None,
    ai_spawns: list[dict[str, Any]] | None = None,
    actor_spawns: list[dict[str, Any]] | None = None,
    building_spawns: list[dict[str, Any]] | dict[str, Any] | None = None,
    raw_patches: dict[str, dict[str, Any]] | None = None,
) -> list[Path]:
    """Write loose RuneSchema files into RuneSchemaCandidate/<ModId>/ according to exportFormat."""
    cfg = resolve_settings(world, settings)
    emitted: list[Path] = []
    if not cfg.get("enabled", True):
        return emitted

    mod_root = Path(mod_root)
    mod_root.mkdir(parents=True, exist_ok=True)
    fmt = cfg.get("exportFormat", "rawJson")
    emit_loose = fmt in ("rawJson", "both")

    reg = cfg.get("region") or {}
    region_id = str(reg.get("id") or sanitize_id(world.get("id", "WorldRegion")))

    # Map PNG is always copied if requested (Helpy reads loose map/*.png even when config is cooked).
    if reg.get("exportMapImage", True) and map_png_source and Path(map_png_source).is_file():
        map_dir = mod_root / "map"
        map_dir.mkdir(parents=True, exist_ok=True)
        dest_png = map_dir / f"{region_id}.png"
        shutil.copy2(map_png_source, dest_png)
        emitted.append(dest_png)

    if not emit_loose:
        return emitted

    region_doc = build_region_document(world, cfg, extra_markers=extra_markers, include_region_bridge=True)
    if region_doc:
        regions_dir = mod_root / "regions"
        regions_dir.mkdir(parents=True, exist_ok=True)
        region_file = regions_dir / f"{region_id}.regions.jsonc"
        region_file.write_text(json.dumps(region_doc, indent=2) + "\n", encoding="utf-8")
        emitted.append(region_file)

    spawns_cfg = cfg.get("spawns") or {}
    spawns_dir = mod_root / "spawns"
    if spawns_cfg.get("exportAiSpawns", True) and ai_spawns:
        spawns_dir.mkdir(parents=True, exist_ok=True)
        p = spawns_dir / "20-WorldBuilder-AI.jsonc"
        p.write_text(json.dumps(ai_spawns, indent=2) + "\n", encoding="utf-8")
        emitted.append(p)
    if spawns_cfg.get("exportActors", True) and actor_spawns:
        spawns_dir.mkdir(parents=True, exist_ok=True)
        p = spawns_dir / "30-WorldBuilder-Actors.jsonc"
        p.write_text(json.dumps(actor_spawns, indent=2) + "\n", encoding="utf-8")
        emitted.append(p)
    if spawns_cfg.get("exportNativeBuildings", True) and building_spawns:
        spawns_dir.mkdir(parents=True, exist_ok=True)
        p = spawns_dir / "60-WorldBuilder-NativeBuildings.json"
        p.write_text(json.dumps(building_spawns, indent=2) + "\n", encoding="utf-8")
        emitted.append(p)

    if raw_patches:
        raw_dir = mod_root / "raw"
        raw_dir.mkdir(parents=True, exist_ok=True)
        for idx, (patch_name, patch_obj) in enumerate(raw_patches.items(), start=1):
            if not patch_obj:
                continue
            fname = f"{10 * idx:02d}-{sanitize_id(patch_name, 'Patch', 48)}.json"
            p = raw_dir / fname
            p.write_text(json.dumps(patch_obj, indent=2) + "\n", encoding="utf-8")
            emitted.append(p)

    return emitted
