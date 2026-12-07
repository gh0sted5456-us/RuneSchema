//! Atomic Recovery Vault (`recovery-vault.json`) mutations and tag normalization.

use serde_json::Value;
use std::fs;
use std::path::{Path, PathBuf};

pub const MIN_COUNT: i32 = 1;
pub const MAX_COUNT: i32 = 10_000;
pub const MAX_TAG_LEN: usize = 40;

pub fn vault_file_path(rssaves_root: &Path) -> PathBuf {
    rssaves_root.join("recovery-vault.json")
}

pub fn normalize_custom_tag(raw: &str) -> String {
    let trimmed = raw.trim().trim_start_matches('#').trim();
    let mut out = String::new();
    let mut last_space = false;
    for c in trimmed.chars() {
        if c.is_control() {
            continue;
        }
        if c.is_whitespace() {
            if !out.is_empty() && !last_space {
                out.push(' ');
                last_space = true;
            }
        } else {
            out.push(c);
            last_space = false;
        }
        if out.len() >= MAX_TAG_LEN {
            break;
        }
    }
    out.trim_end().to_string()
}

pub fn set_vault_item_count(
    rssaves_root: &Path,
    vault_id: &str,
    new_count: i32,
) -> Result<bool, String> {
    if vault_id.is_empty() {
        return Ok(false);
    }
    let clamped = new_count.clamp(MIN_COUNT, MAX_COUNT);
    let path = vault_file_path(rssaves_root);
    let raw = fs::read_to_string(&path).map_err(|e| format!("Failed reading vault: {e}"))?;
    let mut doc: Value =
        serde_json::from_str(&raw).map_err(|e| format!("Failed parsing vault JSON: {e}"))?;

    let items = doc
        .get_mut("items")
        .and_then(Value::as_array_mut)
        .ok_or_else(|| "Vault JSON missing items array".to_string())?;

    let mut found = false;
    for entry in items.iter_mut() {
        let Some(obj) = entry.as_object_mut() else {
            continue;
        };
        if obj.get("vaultId").and_then(Value::as_str) == Some(vault_id) {
            obj.insert("count".into(), Value::from(clamped));
            if let Some(rec) = obj.get_mut("record").and_then(Value::as_object_mut) {
                rec.insert("Count".into(), Value::from(clamped));
                if rec.contains_key("StackSize") {
                    rec.insert("StackSize".into(), Value::from(clamped));
                }
                if rec.contains_key("Quantity") {
                    rec.insert("Quantity".into(), Value::from(clamped));
                }
                if rec.contains_key("Amount") {
                    rec.insert("Amount".into(), Value::from(clamped));
                }
            }
            found = true;
            break;
        }
    }
    if !found {
        return Ok(false);
    }

    let tmp = rssaves_root.join(format!("recovery-vault.json.tmp.{}", std::process::id()));
    let bytes =
        serde_json::to_vec_pretty(&doc).map_err(|e| format!("Failed serializing vault: {e}"))?;
    fs::write(&tmp, &bytes).map_err(|e| format!("Failed writing temp vault: {e}"))?;
    if let Err(e) = fs::rename(&tmp, &path) {
        let _ = fs::remove_file(&path);
        fs::rename(&tmp, &path).map_err(|_| {
            let _ = fs::remove_file(&tmp);
            format!("Failed replacing vault file: {e}")
        })?;
    }
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn updates_both_top_level_count_and_record_count_clamped() {
        let tmp = std::env::temp_dir().join(format!(
            "rs_core_vault_test_{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&tmp);
        fs::create_dir_all(&tmp).unwrap();

        let doc = json!({
            "format": 2,
            "boxCount": 1,
            "items": [
                {
                    "vaultId": "v-test-1",
                    "count": 1,
                    "record": { "ItemData": "ITEM_Rune_Fire", "Count": 1, "StackSize": 1 }
                }
            ]
        });
        fs::write(vault_file_path(&tmp), serde_json::to_vec_pretty(&doc).unwrap()).unwrap();

        assert!(set_vault_item_count(&tmp, "v-test-1", 250).unwrap());
        let after: Value =
            serde_json::from_str(&fs::read_to_string(vault_file_path(&tmp)).unwrap()).unwrap();
        assert_eq!(after["items"][0]["count"], 250);
        assert_eq!(after["items"][0]["record"]["Count"], 250);
        assert_eq!(after["items"][0]["record"]["StackSize"], 250);

        // Clamps above MAX_COUNT
        assert!(set_vault_item_count(&tmp, "v-test-1", 999_999).unwrap());
        let after2: Value =
            serde_json::from_str(&fs::read_to_string(vault_file_path(&tmp)).unwrap()).unwrap();
        assert_eq!(after2["items"][0]["count"], MAX_COUNT);

        let _ = fs::remove_dir_all(&tmp);
    }

    #[test]
    fn normalizes_tags() {
        assert_eq!(normalize_custom_tag("  ##Fire   Runes \t "), "Fire Runes");
    }
}
