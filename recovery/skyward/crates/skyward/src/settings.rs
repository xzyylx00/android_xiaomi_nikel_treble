//! Where what the pages keep between starts lives: the settings, and the
//! WLAN networks joined with their passwords, each in a file of the
//! recovery's own on /metadata, which every phone here has, which needs no
//! screen lock to open, and which is there before the data partition opens,
//! in fastboot too. Where /metadata holds no filesystem (nikel keeps it raw),
//! the files live on the data partition under /data/skyward instead; they
//! are then lost when the data partition is wiped, as everything there is.
//! Skyward keeps /metadata read-only; it is writable only while a file is
//! written.

use anyhow::{bail, Context, Result};
use skyward_block::mount;
use skyward_net::saved::SavedNetworks;
use skyward_ui::settings::{Kept, Settings};
use std::fs::{self, File, OpenOptions};
use std::io::{ErrorKind, Write};
use std::os::unix::fs::OpenOptionsExt;
use std::path::Path;

const METADATA: &str = "/metadata";
const FOLDER: &str = "/metadata/skyward";
const DATA_FOLDER: &str = "/data/skyward";
const SETTINGS_FILE: &str = "settings.json";
/// The networks joined. Their passwords are in it, so it is root's alone
/// to read and to write.
const NETWORKS_FILE: &str = "networks.json";
const NETWORKS_MODE: u32 = 0o600;

/// What the settings file holds. The recovery starts as well where it
/// cannot be read, as with /metadata damaged, so why goes to the kernel
/// log.
pub fn read() -> Result<Kept> {
    match with_store(|folder, _| read_file(folder, SETTINGS_FILE, Settings::read)) {
        Ok(kept) => Ok(kept),
        Err(e) => {
            skyward_sys::kmsg(&format!("the settings were not read: {e:#}"))?;
            Ok(Kept::Unreadable)
        }
    }
}

fn read_file<T>(folder: &Path, name: &str, parse: impl FnOnce(&str) -> Result<T>) -> Result<Kept<T>> {
    let file = folder.join(name);
    match fs::read_to_string(&file) {
        Ok(text) => match parse(&text) {
            Ok(value) => Ok(Kept::Held(Box::new(value))),
            Err(e) => {
                skyward_sys::kmsg(&format!("{} does not read, and is written afresh: {e:#}", file.display()))?;
                Ok(Kept::Nothing)
            }
        },
        Err(e) if e.kind() == ErrorKind::NotFound => Ok(Kept::Nothing),
        Err(e) => Err(e).with_context(|| format!("read {}", file.display())),
    }
}

/// What the file of networks holds, read as the settings are.
pub fn read_networks() -> Result<Kept<SavedNetworks>> {
    match with_store(|folder, _| read_file(folder, NETWORKS_FILE, |text| SavedNetworks::read(text).context("read the networks"))) {
        Ok(kept) => Ok(kept),
        Err(e) => {
            skyward_sys::kmsg(&format!("the networks kept were not read: {e:#}"))?;
            Ok(Kept::Unreadable)
        }
    }
}

/// Write `settings` whole: into a file beside theirs, flushed, then moved
/// over it, with /metadata writable only meanwhile.
pub fn write(settings: &Settings) -> Result<()> {
    write_whole(SETTINGS_FILE, &settings.text(), None)
}

/// Write `networks` whole, as the settings are written, into a file no one
/// but root reads.
pub fn write_networks(networks: &SavedNetworks) -> Result<()> {
    write_whole(NETWORKS_FILE, &networks.text(), Some(NETWORKS_MODE))
}

fn write_whole(name: &str, text: &str, mode: Option<u32>) -> Result<()> {
    with_store(|folder, metadata| {
        if metadata {
            skyward_vab::metadata_writable(true)?;
        }
        let wrote = write_file(folder, name, text, mode);
        if metadata {
            let back = skyward_vab::metadata_writable(false);
            wrote?;
            back
        } else {
            wrote
        }
    })
}

/// Write `text` into a file beside `file`, then move it over `file`. With a
/// `mode`, the file is made anew with it, so that what an earlier write
/// left behind lends it no other.
fn write_file(folder: &Path, name: &str, text: &str, mode: Option<u32>) -> Result<()> {
    let file = folder.join(name);
    let writing = folder.join(format!("{name}.new"));
    fs::create_dir_all(folder).with_context(|| format!("make {}", folder.display()))?;
    let mut made = match mode {
        None => File::create(&writing).with_context(|| format!("make {}", writing.display()))?,
        Some(mode) => {
            match fs::remove_file(&writing) {
                Err(e) if e.kind() != ErrorKind::NotFound => return Err(e).with_context(|| format!("take away {}", writing.display())),
                _ => {}
            }
            OpenOptions::new()
                .write(true)
                .create_new(true)
                .mode(mode)
                .open(&writing)
                .with_context(|| format!("make {}", writing.display()))?
        }
    };
    made.write_all(text.as_bytes()).with_context(|| format!("write {}", writing.display()))?;
    made.sync_all().with_context(|| format!("write {}", writing.display()))?;
    fs::rename(&writing, &file).with_context(|| format!("move {} over {}", writing.display(), file.display()))?;
    File::open(folder).and_then(|folder| folder.sync_all()).with_context(|| format!("write {}", folder.display()))
}

/// Do `work` on /metadata, mounted read-only for the moment where it is not
/// mounted, as in fastboot, and taken away again after. A partition that
/// holds no filesystem at all (nikel's raw metadata) falls back to
/// /data/skyward when /data is mounted.
fn with_store<T>(work: impl FnOnce(&Path, bool) -> Result<T>) -> Result<T> {
    let at = Path::new(METADATA);
    if mount::is_mount_point(at)? {
        return work(Path::new(FOLDER), true);
    }
    if mount::mount_ro(&Path::new(skyward_block::BY_NAME).join("metadata"), at).is_ok() {
        let done = work(Path::new(FOLDER), true);
        mount::umount(at)?;
        return done;
    }
    if !mount::is_mount_point(Path::new("/data"))? {
        bail!("{METADATA} holds no filesystem and /data is not mounted");
    }
    work(Path::new(DATA_FOLDER), false)
}
