/**
 * WorldBuilder — RuneSchema Editor Plugin (TypeScript core module, order = 10).
 *
 * Drop into AstralWorldBuilder at: app/src/core/plugins/runeschemaPlugin.ts
 * Aligns 1:1 with RuneSchema 0.9.0.9+ (/regions schema + cooked DT_*_RuneSchemaConfig)
 * and AstralWorldBuilder's existing app/src/core/world.ts & regionMap.ts.
 */

export type RuneSchemaExportFormat = 'rawJson' | 'cookedPak' | 'both';
export type RegionBridgeBoundsMode = 'playerFollowing' | 'regionBounds';
export type RegionBridgeWeatherProfile = 'dynamic' | 'clear' | 'overcast' | 'rain' | 'storm' | 'snow';

export interface RegionBridgeNavMeshSettings {
  enabled?: boolean;
  boundsMode?: RegionBridgeBoundsMode;
  genRadiusCm?: number;
  remRadiusCm?: number;
  hysteresisM?: number;
}

export interface RegionBridgeWeatherSettings {
  enabled?: boolean;
  syncFromWorldSky?: boolean;
  profile?: RegionBridgeWeatherProfile;
  fallbackWeatherTag?: string;
}

export interface RegionBridgeGroundSafetySettings {
  enabled?: boolean;
  traceUpCm?: number;
  traceDownCm?: number;
}

export interface RegionBridgeSettings {
  navMesh?: RegionBridgeNavMeshSettings;
  weather?: RegionBridgeWeatherSettings;
  utilityMagic?: { enabled?: boolean };
  groundSafety?: RegionBridgeGroundSafetySettings;
  eventOverlap?: { enabled?: boolean };
  building?: { allowBuilding?: boolean };
}

export interface RuneSchemaRegionMarker {
  id: string;
  label?: string;
  kind?: string;
  world?: string;
  location: [number, number] | [number, number, number];
}

export interface RuneSchemaRegionSettings {
  enabled?: boolean;
  id?: string;
  title?: string;
  group?: string;
  regionTag?: string;
  description?: string;
  world?: string;
  powerLevel?: number;
  overview?: boolean;
  spawnNativeRegion?: boolean;
  showBanner?: boolean;
  bannerOnEveryEntry?: boolean;
  bannerCooldownSeconds?: number;
  enableFarSystems?: boolean;
  weatherTag?: string;
  weatherType?: string;
  regionId?: number;
  questRegion?: string;
  journalMapRegion?: string;
  journalRegionId?: number;
  teleportTargetName?: string;
  boundsMode?: 'autoTerrain' | 'custom';
  min?: [number, number];
  max?: [number, number];
  minZ?: number;
  maxZ?: number;
  landingLocation?: [number, number, number];
  polygon?: [number, number][];
  exportMapImage?: boolean;
  cookMapTexture?: boolean;
  image?: string;
  mapTexture?: string;
  markers?: RuneSchemaRegionMarker[];
}

export interface RuneSchemaPluginSettings {
  enabled?: boolean;
  exportFormat?: RuneSchemaExportFormat;
  modId?: string;
  contentRoot?: string;
  minimumRuneSchemaVersion?: string;
  requireRegionBridge?: boolean;
  region?: RuneSchemaRegionSettings;
  regionBridge?: RegionBridgeSettings;
  spawns?: {
    exportNativeBuildings?: boolean;
    exportActors?: boolean;
    exportAiSpawns?: boolean;
  };
  rawPatches?: Array<{ name?: string; patch: Record<string, unknown> }>;
}

export interface ValidationResult {
  errors: string[];
  warnings: string[];
}

export const RUNESCHEMA_PLUGIN_ID = 'runeSchema';
export const RUNESCHEMA_PLUGIN_ORDER = 10;
export const RUNESCHEMA_MIN_VERSION = '0.9.0.9';
export const HOST_WORLD_PATH = '/Game/Maps/World/L_World.L_World';

const TAG_RE = /^[A-Za-z0-9_-]+(?:\.[A-Za-z0-9_-]+)*$/;
const ID_RE = /^[A-Za-z0-9_.-]{1,64}$/;

export function signedArea2D(points: readonly [number, number][]): number {
  if (points.length < 3) return 0;
  let area2 = 0;
  for (let i = 0; i < points.length; i++) {
    const [x1, y1] = points[i];
    const [x2, y2] = points[(i + 1) % points.length];
    area2 += x1 * y2 - x2 * y1;
  }
  return area2;
}

/** Vanilla BP_MapRegion requires negative 2D signed-area winding in Unreal XY. */
export function ensureNegativeSignedArea(points: readonly [number, number][]): [number, number][] {
  const copy = points.map(([x, y]): [number, number] => [x, y]);
  if (copy.length >= 3 && signedArea2D(copy) > 0) copy.reverse();
  return copy;
}

export function buildRegionBridgeJson(rb?: RegionBridgeSettings): Record<string, unknown> | undefined {
  if (!rb) return undefined;
  const nm = rb.navMesh ?? {};
  const w = rb.weather ?? {};
  const um = rb.utilityMagic ?? {};
  const gs = rb.groundSafety ?? {};
  const eo = rb.eventOverlap ?? {};
  const bld = rb.building ?? {};
  const genRadius = nm.genRadiusCm ?? 9500;
  const remRadius = Math.max(genRadius, nm.remRadiusCm ?? 12500);

  const weather: Record<string, unknown> = { Enabled: w.enabled ?? true };
  if (w.profile) weather.Profile = w.profile;
  if (w.fallbackWeatherTag) weather.FallbackWeatherTag = w.fallbackWeatherTag;

  return {
    NavMesh: {
      Enabled: nm.enabled ?? true,
      BoundsMode: nm.boundsMode ?? 'playerFollowing',
      GenRadiusCm: genRadius,
      RemRadiusCm: remRadius,
      HysteresisM: nm.hysteresisM ?? 45,
    },
    Weather: weather,
    UtilityMagic: { Enabled: um.enabled ?? true },
    GroundSafety: {
      Enabled: gs.enabled ?? true,
      TraceUpCm: gs.traceUpCm ?? 500,
      TraceDownCm: gs.traceDownCm ?? 1500,
    },
    EventOverlap: { Enabled: eo.enabled ?? true },
    AllowBuilding: bld.allowBuilding ?? true,
  };
}

export function serializeRuneSchemaRegionFields(
  region: RuneSchemaRegionSettings = {},
  regionBridge?: RegionBridgeSettings,
): Record<string, unknown> {
  const out: Record<string, unknown> = {};
  if (region.regionTag !== undefined) out.RegionTag = region.regionTag;
  if (region.weatherTag !== undefined) out.WeatherTag = region.weatherTag;
  if (region.weatherType !== undefined) out.WeatherType = region.weatherType;
  if (region.powerLevel !== undefined) out.PowerLevel = region.powerLevel;
  if (region.overview !== undefined) out.Overview = region.overview;
  if (region.spawnNativeRegion !== undefined) out.SpawnNativeRegion = region.spawnNativeRegion;
  if (region.showBanner !== undefined) out.ShowBanner = region.showBanner;
  if (region.bannerOnEveryEntry !== undefined) out.BannerOnEveryEntry = region.bannerOnEveryEntry;
  if (region.bannerCooldownSeconds !== undefined) out.BannerCooldownSeconds = region.bannerCooldownSeconds;
  if (region.enableFarSystems !== undefined) out.EnableFarSystems = region.enableFarSystems;
  if (region.regionId !== undefined) out.RegionId = region.regionId;
  if (region.questRegion !== undefined) out.QuestRegion = region.questRegion;
  if (region.journalMapRegion !== undefined) out.JournalMapRegion = region.journalMapRegion;
  if (region.journalRegionId !== undefined) out.JournalRegionId = region.journalRegionId;
  if (region.teleportTargetName !== undefined) out.TeleportTargetName = region.teleportTargetName;
  if (region.mapTexture !== undefined) out.MapTexture = region.mapTexture;
  const rbJson = buildRegionBridgeJson(regionBridge);
  if (rbJson) out.RegionBridge = rbJson;
  return out;
}

export function validateRuneSchemaPluginSettings(settings: RuneSchemaPluginSettings): ValidationResult {
  const errors: string[] = [];
  const warnings: string[] = [];
  if (settings.enabled === false) return { errors, warnings };

  const fmt = settings.exportFormat ?? 'rawJson';
  if (!['rawJson', 'cookedPak', 'both'].includes(fmt)) {
    errors.push(`Unsupported exportFormat "${String(fmt)}". Use rawJson, cookedPak, or both.`);
  }

  const reg = settings.region;
  if (reg && reg.enabled !== false) {
    if (reg.regionTag && (reg.regionTag.length > 128 || !TAG_RE.test(reg.regionTag))) {
      errors.push('region.regionTag must be a dotted GameplayTag up to 128 chars.');
    }
    if (reg.weatherTag && (reg.weatherTag.length > 128 || !TAG_RE.test(reg.weatherTag))) {
      errors.push('region.weatherTag must be a dotted GameplayTag up to 128 chars.');
    }
    if (reg.weatherType && !ID_RE.test(reg.weatherType)) {
      errors.push('region.weatherType must be a valid EWeatherType name (1-64 chars).');
    }
    if (reg.powerLevel !== undefined && (!Number.isInteger(reg.powerLevel) || reg.powerLevel < 0 || reg.powerLevel > 999)) {
      errors.push('region.powerLevel must be an integer from 0 to 999.');
    }
    if (reg.regionId !== undefined && (!Number.isInteger(reg.regionId) || reg.regionId < 0 || reg.regionId > 255)) {
      errors.push('region.regionId must be an integer from 0 to 255.');
    }
    if (reg.bannerCooldownSeconds !== undefined && (reg.bannerCooldownSeconds < 0 || reg.bannerCooldownSeconds > 86400)) {
      errors.push('region.bannerCooldownSeconds must be between 0 and 86400.');
    }
    if (reg.polygon && reg.polygon.length >= 3 && signedArea2D(reg.polygon) > 0) {
      warnings.push('region.polygon has positive signed area and will be reversed on export to match vanilla BP_MapRegion.');
    }
  }

  const nm = settings.regionBridge?.navMesh;
  if (nm) {
    if (nm.genRadiusCm !== undefined && (nm.genRadiusCm < 1000 || nm.genRadiusCm > 100000)) {
      errors.push('regionBridge.navMesh.genRadiusCm must be between 1000 and 100000.');
    }
    if (nm.remRadiusCm !== undefined && (nm.remRadiusCm < 1000 || nm.remRadiusCm > 150000)) {
      errors.push('regionBridge.navMesh.remRadiusCm must be between 1000 and 150000.');
    }
    if (nm.hysteresisM !== undefined && (nm.hysteresisM < 5 || nm.hysteresisM > 500)) {
      errors.push('regionBridge.navMesh.hysteresisM must be between 5 and 500.');
    }
  }

  const fbTag = settings.regionBridge?.weather?.fallbackWeatherTag;
  if (fbTag && (fbTag.length > 128 || !TAG_RE.test(fbTag))) {
    errors.push('regionBridge.weather.fallbackWeatherTag must be a dotted GameplayTag up to 128 chars.');
  }

  return { errors, warnings };
}
