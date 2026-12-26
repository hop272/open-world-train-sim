//! Platform user-folder helpers.
//!
//! On Windows the XDG variables and `HOME` are normally absent, so the game
//! falls back to `%APPDATA%` or `%LOCALAPPDATA%` instead of the working
//! directory. Linux keeps its existing XDG and `HOME` paths.

use std::path::PathBuf;

#[cfg(windows)]
fn env_dir(key: &str) -> Option<PathBuf> {
    std::env::var_os(key)
        .filter(|value| !value.is_empty())
        .map(PathBuf::from)
}

/// Roaming app data (`%APPDATA%`, then `%LOCALAPPDATA%`) on Windows.
#[cfg(windows)]
pub(crate) fn roaming_appdata_dir() -> Option<PathBuf> {
    env_dir("APPDATA").or_else(|| env_dir("LOCALAPPDATA"))
}

/// Local app data (`%LOCALAPPDATA%`, then `%APPDATA%`) on Windows.
#[cfg(windows)]
pub(crate) fn local_appdata_dir() -> Option<PathBuf> {
    env_dir("LOCALAPPDATA").or_else(|| env_dir("APPDATA"))
}

#[cfg(not(windows))]
pub(crate) fn roaming_appdata_dir() -> Option<PathBuf> {
    None
}

#[cfg(not(windows))]
pub(crate) fn local_appdata_dir() -> Option<PathBuf> {
    None
}
