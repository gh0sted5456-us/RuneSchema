//! Extracts cooked `RuneSchema/<subloader>/*` files from UE4/UE5 `.pak` (v3, v10, v11)
//! archives into a stamp-cached per-mod staging directory so all RuneSchema subloaders
//! load cooked pak definitions first and let loose `mods/<Mod>/<subloader>/` files
//! append or override cleanly.

use flate2::read::{GzDecoder, ZlibDecoder};
use serde::{Deserialize, Serialize};
use std::collections::BTreeSet;
use std::fs::{self, File};
use std::io::{Read, Seek, SeekFrom};
use std::path::{Component, Path, PathBuf};
use std::time::UNIX_EPOCH;

const PAK_MAGIC: u32 = 0x5a6f_12e1;
const MAX_ENTRIES: usize = 524_288;
const MAX_INDEX_BYTES: u64 = 64 * 1024 * 1024;
const MAX_EXTRACT_FILE_BYTES: u64 = 128 * 1024 * 1024;

const ALLOWED_SUBLOADERS: &[&str] = &[
    "assets",
    "blueprints",
    "buildings",
    "courses",
    "dialogue",
    "effects",
    "enums",
    "equipment",
    "events",
    "journal",
    "lore",
    "mounts",
    "movies",
    "nameplates",
    "niagara",
    "npc",
    "players",
    "quests",
    "raw",
    "raws",
    "recipes",
    "regions",
    "registry",
    "skills",
    "spawns",
    "spells",
    "strings",
    "vendors",
];

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
struct PakStampEntry {
    path: String,
    size: u64,
    mtime_secs: u64,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
struct StageStamp {
    version: u32,
    paks: Vec<PakStampEntry>,
    has_files: bool,
}

struct BufReader<'a> {
    data: &'a [u8],
    at: usize,
}

impl<'a> BufReader<'a> {
    fn new(data: &'a [u8]) -> Self {
        Self { data, at: 0 }
    }

    fn take(&mut self, n: usize) -> Result<&'a [u8], String> {
        if n > self.data.len().saturating_sub(self.at) {
            return Err("Truncated PAK index".into());
        }
        let slice = &self.data[self.at..self.at + n];
        self.at += n;
        Ok(slice)
    }

    fn u8(&mut self) -> Result<u8, String> {
        Ok(self.take(1)?[0])
    }

    fn u32(&mut self) -> Result<u32, String> {
        let b = self.take(4)?;
        Ok(u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }

    fn i32(&mut self) -> Result<i32, String> {
        let b = self.take(4)?;
        Ok(i32::from_le_bytes([b[0], b[1], b[2], b[3]]))
    }

    fn u64(&mut self) -> Result<u64, String> {
        let b = self.take(8)?;
        Ok(u64::from_le_bytes([
            b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7],
        ]))
    }

    fn fstring(&mut self) -> Result<String, String> {
        let size = self.i32()?;
        if size == 0 {
            return Ok(String::new());
        }
        if size == i32::MIN || size.unsigned_abs() > 4096 {
            return Err("PAK FString length out of bounds".into());
        }
        if size < 0 {
            let count = (-size) as usize;
            let raw = self.take(count * 2)?;
            let mut u16s = Vec::with_capacity(count);
            for chunk in raw.chunks_exact(2) {
                u16s.push(u16::from_le_bytes([chunk[0], chunk[1]]));
            }
            if u16s.last() == Some(&0) {
                u16s.pop();
            }
            String::from_utf16(&u16s).map_err(|_| "Invalid UTF-16 in PAK path".into())
        } else {
            let raw = self.take(size as usize)?;
            let trimmed = if raw.last() == Some(&0) {
                &raw[..raw.len() - 1]
            } else {
                raw
            };
            Ok(String::from_utf8_lossy(trimmed).into_owned())
        }
    }
}

fn read_exact_at(file: &mut File, offset: u64, len: usize) -> Result<Vec<u8>, String> {
    file.seek(SeekFrom::Start(offset))
        .map_err(|e| format!("PAK seek failed: {e}"))?;
    let mut buf = vec![0u8; len];
    file.read_exact(&mut buf)
        .map_err(|e| format!("PAK read failed: {e}"))?;
    Ok(buf)
}

fn sanitize_mod_dir_name(raw: &str) -> String {
    let mut out = String::with_capacity(raw.len());
    for c in raw.chars() {
        if c.is_ascii_alphanumeric() || c == '-' || c == '_' {
            out.push(c);
        } else {
            out.push('_');
        }
    }
    if out.is_empty() {
        "mod".into()
    } else {
        out
    }
}

/// Extracts the relative `<subloader>/<rest>` or `item-delivery.json` path if `pak_path`
/// contains a `RuneSchema/` folder segment. Rejects path traversal.
pub fn extract_runeschema_relpath(pak_path: &str) -> Option<PathBuf> {
    let normalized = pak_path.replace('\\', "/");
    let parts: Vec<&str> = normalized.split('/').filter(|s| !s.is_empty()).collect();
    let rs_idx = parts.iter().position(|p| p.eq_ignore_ascii_case("runeschema"))?;
    let tail = &parts[rs_idx + 1..];
    if tail.is_empty() {
        return None;
    }
    let first = tail[0];
    let allowed = if tail.len() == 1 {
        first.eq_ignore_ascii_case("item-delivery.json")
    } else {
        ALLOWED_SUBLOADERS
            .iter()
            .any(|s| s.eq_ignore_ascii_case(first))
    };
    if !allowed {
        return None;
    }
    let mut out = PathBuf::new();
    for seg in tail {
        if *seg == "." || *seg == ".." || seg.contains(':') || seg.contains('\0') {
            return None;
        }
        out.push(seg);
    }
    // Verify purely normal components
    if out
        .components()
        .any(|c| !matches!(c, Component::Normal(_)))
    {
        return None;
    }
    Some(out)
}

fn decompress_block(method: &str, data: &[u8]) -> Result<Vec<u8>, String> {
    let mut out = Vec::new();
    if method.eq_ignore_ascii_case("Zlib") {
        let mut dec = ZlibDecoder::new(data);
        dec.read_to_end(&mut out)
            .map_err(|e| format!("Zlib decompress failed: {e}"))?;
        Ok(out)
    } else if method.eq_ignore_ascii_case("Gzip") {
        let mut dec = GzDecoder::new(data);
        dec.read_to_end(&mut out)
            .map_err(|e| format!("Gzip decompress failed: {e}"))?;
        Ok(out)
    } else {
        Err(format!("Unsupported PAK compression method '{method}'"))
    }
}

/// Reads payload bytes for an entry whose inline `FPakEntry` header starts at `entry_offset`.
fn read_entry_payload(
    file: &mut File,
    file_size: u64,
    entry_offset: u64,
    pak_version: u32,
    compression_methods: &[String],
) -> Result<Vec<u8>, String> {
    if entry_offset >= file_size {
        return Err("PAK entry offset out of range".into());
    }
    // Read inline FPakEntry header (fixed part = 8+8+8+4+20 = 48 bytes)
    let hdr_bytes = read_exact_at(file, entry_offset, 48)?;
    let mut r = BufReader::new(&hdr_bytes);
    let _inline_offset = r.u64()?;
    let compressed_size = r.u64()?;
    let uncompressed_size = r.u64()?;
    let comp_method_idx = r.u32()?;
    let _sha1 = r.take(20)?;

    if uncompressed_size > MAX_EXTRACT_FILE_BYTES || compressed_size > MAX_EXTRACT_FILE_BYTES {
        return Err("PAK entry exceeds extraction size limit".into());
    }

    let mut cursor = entry_offset + 48;
    let mut blocks: Vec<(u64, u64)> = Vec::new();
    if comp_method_idx != 0 {
        let count_bytes = read_exact_at(file, cursor, 4)?;
        let block_count = u32::from_le_bytes([
            count_bytes[0],
            count_bytes[1],
            count_bytes[2],
            count_bytes[3],
        ]) as usize;
        cursor += 4;
        if block_count > 65_536 {
            return Err("PAK compression block count out of bounds".into());
        }
        let blk_bytes = read_exact_at(file, cursor, block_count * 16)?;
        let mut br = BufReader::new(&blk_bytes);
        for _ in 0..block_count {
            let start = br.u64()?;
            let end = br.u64()?;
            blocks.push((start, end));
        }
        cursor += (block_count * 16) as u64;
    }

    // flags (u8) + compression_block_size (u32) = 5 bytes
    let tail_bytes = read_exact_at(file, cursor, 5)?;
    let flags = tail_bytes[0];
    let encrypted = (flags & 1) != 0;
    let deleted = (flags & 2) != 0;
    cursor += 5;

    if encrypted || deleted {
        return Err("Encrypted or deleted PAK entry".into());
    }

    if comp_method_idx == 0 {
        if cursor + uncompressed_size > file_size {
            return Err("Uncompressed PAK payload out of bounds".into());
        }
        return read_exact_at(file, cursor, uncompressed_size as usize);
    }

    let method_name = if pak_version <= 7 {
        match comp_method_idx {
            1 => "Zlib",
            2 => "Gzip",
            _ => "Unknown",
        }
    } else {
        compression_methods
            .get((comp_method_idx - 1) as usize)
            .map(String::as_str)
            .unwrap_or("Unknown")
    };

    let mut out = Vec::with_capacity(uncompressed_size as usize);
    for (start, end) in blocks {
        let abs_start = if pak_version >= 5 {
            entry_offset.saturating_add(start)
        } else {
            start
        };
        let abs_end = if pak_version >= 5 {
            entry_offset.saturating_add(end)
        } else {
            end
        };
        if abs_end < abs_start || abs_end > file_size {
            return Err("Compressed PAK block range invalid".into());
        }
        let raw_block = read_exact_at(file, abs_start, (abs_end - abs_start) as usize)?;
        let dec = decompress_block(method_name, &raw_block)?;
        out.extend_from_slice(&dec);
    }
    if out.len() > uncompressed_size as usize {
        out.truncate(uncompressed_size as usize);
    }
    Ok(out)
}

fn decode_encoded_entry_offset(encoded: &[u8], loc: usize) -> Result<u64, String> {
    if loc + 4 > encoded.len() {
        return Err("EncodedPakEntries offset out of bounds".into());
    }
    let mut r = BufReader::new(&encoded[loc..]);
    let flags = r.u32()?;
    let b_encrypted = ((flags >> 22) & 1) != 0;
    if b_encrypted {
        return Err("Encrypted PAK entry".into());
    }
    let b_offset_32 = ((flags >> 31) & 1) != 0;
    let offset = if b_offset_32 {
        r.u32()? as u64
    } else {
        r.u64()?
    };
    Ok(offset)
}

fn extract_pak_file(pak_path: &Path, stage_root: &Path) -> Result<usize, String> {
    let mut file = File::open(pak_path).map_err(|e| format!("Open PAK failed: {e}"))?;
    let file_size = file
        .metadata()
        .map_err(|e| format!("Stat PAK failed: {e}"))?
        .len();

    // Check legacy v3 footer (44 bytes)
    if file_size >= 44 {
        let tail = read_exact_at(&mut file, file_size - 44, 44)?;
        let mut r = BufReader::new(&tail);
        if r.u32()? == PAK_MAGIC {
            let version = r.u32()?;
            if version == 3 {
                let idx_off = r.u64()?;
                let idx_size = r.u64()?;
                if idx_size > MAX_INDEX_BYTES || idx_off + idx_size > file_size - 44 {
                    return Err("Legacy PAK index range invalid".into());
                }
                let idx_bytes = read_exact_at(&mut file, idx_off, idx_size as usize)?;
                let mut ir = BufReader::new(&idx_bytes);
                let mount = ir.fstring()?;
                let count = ir.u32()? as usize;
                if count > MAX_ENTRIES {
                    return Err("Legacy PAK entry count exceeded".into());
                }
                let mut extracted = 0usize;
                for _ in 0..count {
                    let name = ir.fstring()?;
                    let entry_off = ir.u64()?;
                    let _stored = ir.u64()?;
                    let _uncomp = ir.u64()?;
                    let comp = ir.u32()?;
                    let _sha1 = ir.take(20)?;
                    if comp != 0 {
                        let bcnt = ir.u32()? as usize;
                        ir.take(bcnt * 16)?;
                    }
                    let enc = ir.u8()?;
                    let _blk_sz = ir.u32()?;
                    if enc != 0 {
                        continue;
                    }
                    let full = format!("{}{}", mount, name);
                    if let Some(rel) = extract_runeschema_relpath(&full) {
                        if let Ok(payload) =
                            read_entry_payload(&mut file, file_size, entry_off, 3, &[])
                        {
                            let dest = stage_root.join(&rel);
                            if let Some(parent) = dest.parent() {
                                let _ = fs::create_dir_all(parent);
                            }
                            if fs::write(&dest, &payload).is_ok() {
                                extracted += 1;
                            }
                        }
                    }
                }
                return Ok(extracted);
            }
        }
    }

    // Check UE5 v10/v11 footer (221 bytes)
    if file_size < 221 {
        return Ok(0);
    }
    let footer = read_exact_at(&mut file, file_size - 221, 221)?;
    let mut fr = BufReader::new(&footer);
    let _guid = fr.take(16)?;
    let encrypted_index = fr.u8()?;
    if encrypted_index != 0 {
        return Ok(0);
    }
    if fr.u32()? != PAK_MAGIC {
        return Ok(0);
    }
    let version = fr.u32()?;
    if version != 10 && version != 11 {
        return Ok(0);
    }
    let idx_off = fr.u64()?;
    let idx_size = fr.u64()?;
    let _idx_hash = fr.take(20)?;
    let mut comp_methods = Vec::with_capacity(5);
    for _ in 0..5 {
        let slot = fr.take(32)?;
        let nul = slot.iter().position(|&b| b == 0).unwrap_or(slot.len());
        comp_methods.push(String::from_utf8_lossy(&slot[..nul]).into_owned());
    }
    if idx_size > MAX_INDEX_BYTES || idx_off + idx_size > file_size - 221 {
        return Err("PAK primary index range invalid".into());
    }
    let primary = read_exact_at(&mut file, idx_off, idx_size as usize)?;
    let mut pr = BufReader::new(&primary);
    let mount = pr.fstring()?;
    let total = pr.u32()? as usize;
    let _path_hash_seed = pr.u64()?;
    if pr.u32()? != 0 {
        pr.take(36)?; // PathHashIndex offset(8) + size(8) + hash(20)
    }
    if pr.u32()? == 0 {
        return Ok(0); // No FullDirectoryIndex
    }
    let dir_off = pr.u64()?;
    let dir_size = pr.u64()?;
    let _dir_hash = pr.take(20)?;
    let encoded_len = pr.u32()? as usize;
    let encoded_entries = pr.take(encoded_len)?;
    // Unencoded Files array (fallback for negative locations)
    let mut unencoded_offsets: Vec<u64> = Vec::new();
    if pr.at + 4 <= primary.len() {
        let files_count = pr.u32()? as usize;
        for _ in 0..files_count {
            let off = pr.u64()?;
            let _sz = pr.u64()?;
            let _uncomp = pr.u64()?;
            let comp = pr.u32()?;
            let _sha1 = pr.take(20)?;
            if comp != 0 {
                let bcnt = pr.u32()? as usize;
                pr.take(bcnt * 16)?;
            }
            let _flags = pr.u8()?;
            let _blk = pr.u32()?;
            unencoded_offsets.push(off);
        }
    }

    if dir_size > MAX_INDEX_BYTES || dir_off + dir_size > file_size - 221 {
        return Err("PAK directory index range invalid".into());
    }
    let dir_bytes = read_exact_at(&mut file, dir_off, dir_size as usize)?;
    let mut dr = BufReader::new(&dir_bytes);
    let dir_count = dr.u32()? as usize;
    let mut seen = 0usize;
    let mut extracted = 0usize;

    for _ in 0..dir_count {
        let folder = dr.fstring()?;
        let file_count = dr.u32()? as usize;
        for _ in 0..file_count {
            seen += 1;
            if seen > total || seen > MAX_ENTRIES {
                return Err("PAK directory count mismatch".into());
            }
            let name = dr.fstring()?;
            let location = dr.i32()?;
            if location == i32::MIN || location == i32::MAX {
                continue;
            }
            let full = format!("{}{}{}", mount, if folder == "/" { "" } else { &folder }, name);
            let Some(rel) = extract_runeschema_relpath(&full) else {
                continue;
            };
            let entry_offset = if location >= 0 {
                match decode_encoded_entry_offset(encoded_entries, location as usize) {
                    Ok(o) => o,
                    Err(_) => continue,
                }
            } else {
                let idx = (-location - 1) as usize;
                match unencoded_offsets.get(idx) {
                    Some(&o) => o,
                    None => continue,
                }
            };
            if let Ok(payload) =
                read_entry_payload(&mut file, file_size, entry_offset, version, &comp_methods)
            {
                let dest = stage_root.join(&rel);
                if let Some(parent) = dest.parent() {
                    let _ = fs::create_dir_all(parent);
                }
                if fs::write(&dest, &payload).is_ok() {
                    extracted += 1;
                }
            }
        }
    }
    Ok(extracted)
}

fn collect_mod_paks(mod_dir: &Path) -> Vec<PathBuf> {
    let mut dirs = BTreeSet::new();
    dirs.insert(mod_dir.to_path_buf());
    for sub in ["paks", "logicmods"] {
        let candidate = mod_dir.join(sub);
        if candidate.is_dir() {
            dirs.insert(candidate.clone());
            if let Ok(rd) = fs::read_dir(&candidate) {
                for entry in rd.flatten() {
                    let p = entry.path();
                    if p.is_dir() {
                        dirs.insert(p);
                    }
                }
            }
        }
    }
    let mut paks = Vec::new();
    for dir in dirs {
        if let Ok(rd) = fs::read_dir(&dir) {
            for entry in rd.flatten() {
                let p = entry.path();
                if p.is_file()
                    && p.extension()
                        .and_then(|e| e.to_str())
                        .map(|e| e.eq_ignore_ascii_case("pak"))
                        .unwrap_or(false)
                {
                    paks.push(p);
                }
            }
        }
    }
    paks.sort();
    paks
}

/// Syncs cooked `RuneSchema/` folders from a mod's `.pak` files into
/// `<cache_dir>/pak-runeschema/<mod_name>/`. Uses a `.stamp.json` file so unchanged
/// paks incur zero extraction cost. Returns `Ok(Some(stage_dir))` when extracted files
/// exist, or `Ok(None)` when the mod has no pak-bundled `RuneSchema/` files.
pub fn sync_pak_runeschema(
    mod_dir: &Path,
    cache_dir: &Path,
    mod_name: &str,
) -> Result<Option<PathBuf>, String> {
    if cache_dir.as_os_str().is_empty() || !mod_dir.is_dir() {
        return Ok(None);
    }
    let paks = collect_mod_paks(mod_dir);
    let stage_root = cache_dir
        .join("pak-runeschema")
        .join(sanitize_mod_dir_name(mod_name));
    let stamp_path = stage_root.join(".stamp.json");

    if paks.is_empty() {
        if stage_root.exists() {
            let _ = fs::remove_dir_all(&stage_root);
        }
        return Ok(None);
    }

    let mut pak_stamps = Vec::with_capacity(paks.len());
    for p in &paks {
        let Ok(meta) = fs::metadata(p) else {
            continue;
        };
        let mtime_secs = meta
            .modified()
            .ok()
            .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
            .map(|d| d.as_secs())
            .unwrap_or(0);
        pak_stamps.push(PakStampEntry {
            path: p.to_string_lossy().into_owned(),
            size: meta.len(),
            mtime_secs,
        });
    }

    if let Ok(raw) = fs::read_to_string(&stamp_path) {
        if let Ok(existing) = serde_json::from_str::<StageStamp>(&raw) {
            if existing.version == 1 && existing.paks == pak_stamps {
                return Ok(if existing.has_files {
                    Some(stage_root)
                } else {
                    None
                });
            }
        }
    }

    if stage_root.exists() {
        let _ = fs::remove_dir_all(&stage_root);
    }
    fs::create_dir_all(&stage_root)
        .map_err(|e| format!("Failed creating pak-runeschema stage dir: {e}"))?;

    let mut total_extracted = 0usize;
    for pak in &paks {
        if let Ok(n) = extract_pak_file(pak, &stage_root) {
            total_extracted += n;
        }
    }

    let stamp = StageStamp {
        version: 1,
        paks: pak_stamps,
        has_files: total_extracted > 0,
    };
    if let Ok(bytes) = serde_json::to_vec_pretty(&stamp) {
        let _ = fs::write(&stamp_path, bytes);
    }

    Ok(if total_extracted > 0 {
        Some(stage_root)
    } else {
        None
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use flate2::write::ZlibEncoder;
    use flate2::Compression;
    use std::io::Write;

    fn write_fstring(buf: &mut Vec<u8>, s: &str) {
        let len = (s.len() + 1) as i32;
        buf.extend_from_slice(&len.to_le_bytes());
        buf.extend_from_slice(s.as_bytes());
        buf.push(0);
    }

    fn build_synthetic_pak_v11(entries: &[(&str, &[u8], bool)]) -> Vec<u8> {
        let mut pak = Vec::new();
        let mut encoded = Vec::new();
        let mut dir_entries: Vec<(&str, i32)> = Vec::new();

        for (name, payload, compress) in entries {
            let entry_offset = pak.len() as u64;
            let (stored, method_idx) = if *compress {
                let mut enc = ZlibEncoder::new(Vec::new(), Compression::default());
                enc.write_all(payload).unwrap();
                (enc.finish().unwrap(), 1u32)
            } else {
                (payload.to_vec(), 0u32)
            };

            // Inline FPakEntry header
            pak.extend_from_slice(&0u64.to_le_bytes());
            pak.extend_from_slice(&(stored.len() as u64).to_le_bytes());
            pak.extend_from_slice(&(payload.len() as u64).to_le_bytes());
            pak.extend_from_slice(&method_idx.to_le_bytes());
            pak.extend_from_slice(&[0u8; 20]); // sha1
            if method_idx != 0 {
                let hdr_len = 48 + 4 + 16 + 5;
                pak.extend_from_slice(&1u32.to_le_bytes());
                pak.extend_from_slice(&(hdr_len as u64).to_le_bytes());
                pak.extend_from_slice(&((hdr_len + stored.len()) as u64).to_le_bytes());
            }
            pak.push(0u8); // flags
            pak.extend_from_slice(&0u32.to_le_bytes()); // block_size
            pak.extend_from_slice(&stored);

            // EncodedPakEntry (offset32 + size32 + uncomp32)
            let loc = encoded.len() as i32;
            let flags: u32 = (1 << 31) | (1 << 30) | (1 << 29) | (method_idx << 23);
            encoded.extend_from_slice(&flags.to_le_bytes());
            encoded.extend_from_slice(&(entry_offset as u32).to_le_bytes());
            encoded.extend_from_slice(&(payload.len() as u32).to_le_bytes());
            if method_idx != 0 {
                encoded.extend_from_slice(&(stored.len() as u32).to_le_bytes());
            }
            dir_entries.push((*name, loc));
        }

        // FullDirectoryIndex
        let dir_off = pak.len() as u64;
        let mut dir = Vec::new();
        dir.extend_from_slice(&1u32.to_le_bytes()); // 1 folder
        write_fstring(&mut dir, "/");
        dir.extend_from_slice(&(dir_entries.len() as u32).to_le_bytes());
        for (name, loc) in &dir_entries {
            write_fstring(&mut dir, name);
            dir.extend_from_slice(&loc.to_le_bytes());
        }
        pak.extend_from_slice(&dir);

        // PrimaryIndex
        let idx_off = pak.len() as u64;
        let mut primary = Vec::new();
        write_fstring(&mut primary, "../../../RSDragonwilds/Content/Mods/TestMod/");
        primary.extend_from_slice(&(dir_entries.len() as u32).to_le_bytes());
        primary.extend_from_slice(&0u64.to_le_bytes()); // seed
        primary.extend_from_slice(&0u32.to_le_bytes()); // no path hash index
        primary.extend_from_slice(&1u32.to_le_bytes()); // has full directory index
        primary.extend_from_slice(&dir_off.to_le_bytes());
        primary.extend_from_slice(&(dir.len() as u64).to_le_bytes());
        primary.extend_from_slice(&[0u8; 20]); // dir hash
        primary.extend_from_slice(&(encoded.len() as u32).to_le_bytes());
        primary.extend_from_slice(&encoded);
        primary.extend_from_slice(&0u32.to_le_bytes()); // 0 unencoded files
        pak.extend_from_slice(&primary);

        // Footer (221 bytes)
        pak.extend_from_slice(&[0u8; 16]); // guid
        pak.push(0u8); // not encrypted
        pak.extend_from_slice(&PAK_MAGIC.to_le_bytes());
        pak.extend_from_slice(&11u32.to_le_bytes());
        pak.extend_from_slice(&idx_off.to_le_bytes());
        pak.extend_from_slice(&(primary.len() as u64).to_le_bytes());
        pak.extend_from_slice(&[0u8; 20]); // idx hash
        let mut zlib_slot = [0u8; 32];
        zlib_slot[..4].copy_from_slice(b"Zlib");
        pak.extend_from_slice(&zlib_slot);
        pak.extend_from_slice(&[0u8; 32 * 4]);
        pak
    }

    #[test]
    fn extracts_uncompressed_and_zlib_runeschema_folders_with_stamp_cache() {
        let tmp = std::env::temp_dir().join(format!("rs_core_pak_fs_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&tmp);
        let mod_dir = tmp.join("mods").join("TestMod");
        let paks_dir = mod_dir.join("paks");
        let cache_dir = tmp.join("cache");
        fs::create_dir_all(&paks_dir).unwrap();

        let reg_json = br#"{"Items": ["ITEM_Cooked_1"]}"#;
        let rec_json = br#"{"Recipes": ["REC_Cooked_Zlib"]}"#;
        let pak_bytes = build_synthetic_pak_v11(&[
            ("RuneSchema/registry/base.jsonc", reg_json, false),
            ("RuneSchema/recipes/craft.jsonc", rec_json, true),
            ("Textures/ignored.uasset", b"nope", false),
        ]);
        fs::write(paks_dir.join("TestMod_P.pak"), pak_bytes).unwrap();

        let staged = sync_pak_runeschema(&mod_dir, &cache_dir, "TestMod")
            .unwrap()
            .expect("expected staged dir");
        assert_eq!(
            fs::read(staged.join("registry").join("base.jsonc")).unwrap(),
            reg_json
        );
        assert_eq!(
            fs::read(staged.join("recipes").join("craft.jsonc")).unwrap(),
            rec_json
        );
        assert!(!staged.join("Textures").exists());

        // Second call hits stamp cache cleanly
        let staged2 = sync_pak_runeschema(&mod_dir, &cache_dir, "TestMod")
            .unwrap()
            .expect("expected cached staged dir");
        assert_eq!(staged, staged2);

        let _ = fs::remove_dir_all(&tmp);
    }
}
