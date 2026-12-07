//! Persistent Mod Map Cache (`<CacheDir>/mod-maps/index.json` + `images/*.png`)
//! pruning and live-session reconciliation.

use serde_json::{Map, Value};
use std::collections::HashSet;
use std::fs;
use std::path::{Path, PathBuf};

fn mod_maps_dir(cache_dir: &Path) -> PathBuf {
    cache_dir.join("mod-maps")
}

fn images_dir(cache_dir: &Path) -> PathBuf {
    mod_maps_dir(cache_dir).join("images")
}

fn index_file_path(cache_dir: &Path) -> PathBuf {
    mod_maps_dir(cache_dir).join("index.json")
}

fn sanitize_token(raw: &str) -> String {
    let mut out = String::with_capacity(raw.len());
    for c in raw.chars() {
        if c.is_ascii_alphanumeric() || c == '-' || c == '_' {
            out.push(c);
        } else {
            out.push('_');
        }
    }
    if out.is_empty() {
        "item".into()
    } else {
        out
    }
}

pub fn cached_png_filename(owner: &str, id: &str) -> String {
    format!("{}__{}.png", sanitize_token(owner), sanitize_token(id))
}

fn read_index(cache_dir: &Path) -> Option<Value> {
    let path = index_file_path(cache_dir);
    let raw = fs::read_to_string(path).ok()?;
    serde_json::from_str::<Value>(&raw).ok()
}

fn write_index_atomic(cache_dir: &Path, doc: &Value) -> bool {
    let path = index_file_path(cache_dir);
    let Some(parent) = path.parent() else {
        return false;
    };
    if fs::create_dir_all(parent).is_err() {
        return false;
    }
    let tmp = parent.join("index.json.tmp");
    let Ok(bytes) = serde_json::to_vec_pretty(doc) else {
        return false;
    };
    if fs::write(&tmp, &bytes).is_err() {
        let _ = fs::remove_file(&tmp);
        return false;
    }
    if fs::rename(&tmp, &path).is_err() {
        let _ = fs::remove_file(&path);
        if fs::rename(&tmp, &path).is_err() {
            let _ = fs::remove_file(&tmp);
            return false;
        }
    }
    true
}

fn prune_orphaned_images(cache_dir: &Path, kept_lower_files: &HashSet<String>) -> usize {
    let dir = images_dir(cache_dir);
    let Ok(entries) = fs::read_dir(dir) else {
        return 0;
    };
    let mut removed = 0;
    for entry in entries.flatten() {
        let path = entry.path();
        if !path.is_file() {
            continue;
        }
        let name = path
            .file_name()
            .and_then(|n| n.to_str())
            .unwrap_or("")
            .to_ascii_lowercase();
        if !kept_lower_files.contains(&name) && fs::remove_file(&path).is_ok() {
            removed += 1;
        }
    }
    removed
}

pub fn prune_uninstalled_mods(cache_dir: &Path, installed_owners: &[String]) -> usize {
    if cache_dir.as_os_str().is_empty() {
        return 0;
    }
    let Some(mut doc) = read_index(cache_dir) else {
        return 0;
    };
    let installed: HashSet<String> = installed_owners
        .iter()
        .map(|s| s.to_ascii_lowercase())
        .collect();
    let mut removed = 0usize;
    let mut kept_files = HashSet::new();

    if let Some(areas) = doc.get_mut("Areas").and_then(Value::as_object_mut) {
        let mut next = Map::new();
        for (k, v) in std::mem::take(areas) {
            let area = v.get("Area").and_then(Value::as_object);
            let owner = area
                .and_then(|a| a.get("Owner"))
                .and_then(Value::as_str)
                .unwrap_or("");
            let id = area
                .and_then(|a| a.get("Id"))
                .and_then(Value::as_str)
                .unwrap_or("");
            if owner.is_empty() || !installed.contains(&owner.to_ascii_lowercase()) {
                removed += 1;
            } else {
                kept_files.insert(cached_png_filename(owner, id).to_ascii_lowercase());
                next.insert(k, v);
            }
        }
        *areas = next;
    }

    if let Some(markers) = doc.get_mut("Markers").and_then(Value::as_object_mut) {
        let mut next = Map::new();
        for (k, v) in std::mem::take(markers) {
            let owner = v.get("Owner").and_then(Value::as_str).unwrap_or("");
            if owner.is_empty() || !installed.contains(&owner.to_ascii_lowercase()) {
                removed += 1;
            } else {
                next.insert(k, v);
            }
        }
        *markers = next;
    }

    removed += prune_orphaned_images(cache_dir, &kept_files);
    if removed > 0 {
        let _ = write_index_atomic(cache_dir, &doc);
    }
    removed
}

pub fn reconcile_live_keys(
    cache_dir: &Path,
    live_area_keys: &[String],
    live_marker_keys: &[String],
) -> usize {
    if cache_dir.as_os_str().is_empty() {
        return 0;
    }
    let Some(mut doc) = read_index(cache_dir) else {
        return 0;
    };
    let live_areas: HashSet<String> = live_area_keys
        .iter()
        .map(|s| s.to_ascii_lowercase())
        .collect();
    let live_markers: HashSet<String> = live_marker_keys
        .iter()
        .map(|s| s.to_ascii_lowercase())
        .collect();

    let mut removed = 0usize;
    let mut kept_files = HashSet::new();

    if let Some(areas) = doc.get_mut("Areas").and_then(Value::as_object_mut) {
        let mut next = Map::new();
        for (k, v) in std::mem::take(areas) {
            let area = v.get("Area").and_then(Value::as_object);
            let owner = area
                .and_then(|a| a.get("Owner"))
                .and_then(Value::as_str)
                .unwrap_or("");
            let id = area
                .and_then(|a| a.get("Id"))
                .and_then(Value::as_str)
                .unwrap_or("");
            let key = if !owner.is_empty() && !id.is_empty() {
                format!("{}/{}", owner, id).to_ascii_lowercase()
            } else {
                k.to_ascii_lowercase()
            };
            if !live_areas.contains(&key) {
                removed += 1;
            } else {
                kept_files.insert(cached_png_filename(owner, id).to_ascii_lowercase());
                next.insert(k, v);
            }
        }
        *areas = next;
    }

    if let Some(markers) = doc.get_mut("Markers").and_then(Value::as_object_mut) {
        let mut next = Map::new();
        for (k, v) in std::mem::take(markers) {
            let owner = v.get("Owner").and_then(Value::as_str).unwrap_or("");
            let id = v.get("Id").and_then(Value::as_str).unwrap_or("");
            let key = if !owner.is_empty() && !id.is_empty() {
                format!("{}/{}", owner, id).to_ascii_lowercase()
            } else {
                k.to_ascii_lowercase()
            };
            if !live_markers.contains(&key) {
                removed += 1;
            } else {
                next.insert(k, v);
            }
        }
        *markers = next;
    }

    removed += prune_orphaned_images(cache_dir, &kept_files);
    if removed > 0 {
        let _ = write_index_atomic(cache_dir, &doc);
    }
    removed
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn prunes_uninstalled_and_reconciles_live_regions() {
        let tmp = std::env::temp_dir().join(format!(
            "rs_core_mod_maps_test_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&tmp);
        fs::create_dir_all(images_dir(&tmp)).unwrap();

        let doc = json!({
            "SchemaVersion": 1,
            "Areas": {
                "KeepMod/RegionA": { "Area": { "Owner": "KeepMod", "Id": "RegionA" } },
                "KeepMod/OldTile": { "Area": { "Owner": "KeepMod", "Id": "OldTile" } },
                "RemovedMod/Gone": { "Area": { "Owner": "RemovedMod", "Id": "Gone" } }
            },
            "Markers": {
                "RemovedMod/M1": { "Owner": "RemovedMod", "Id": "M1" }
            }
        });
        fs::write(index_file_path(&tmp), serde_json::to_vec_pretty(&doc).unwrap()).unwrap();
        fs::write(images_dir(&tmp).join("KeepMod__RegionA.png"), b"ok").unwrap();
        fs::write(images_dir(&tmp).join("KeepMod__OldTile.png"), b"old").unwrap();
        fs::write(images_dir(&tmp).join("RemovedMod__Gone.png"), b"gone").unwrap();

        let pruned = prune_uninstalled_mods(&tmp, &["keepmod".into()]);
        assert_eq!(pruned, 3); // 1 area + 1 marker + 1 png
        assert!(!images_dir(&tmp).join("RemovedMod__Gone.png").exists());

        let reconciled = reconcile_live_keys(&tmp, &["keepmod/regiona".into()], &[]);
        assert_eq!(reconciled, 2); // 1 stale tile + 1 stale png
        assert!(images_dir(&tmp).join("KeepMod__RegionA.png").exists());
        assert!(!images_dir(&tmp).join("KeepMod__OldTile.png").exists());

        let _ = fs::remove_dir_all(&tmp);
    }
}
