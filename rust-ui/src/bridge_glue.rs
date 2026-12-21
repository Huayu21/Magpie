//! Host-side glue for the C++ core bridge.

pub mod bridge;

use crate::bridge::{BridgeStatus, EXPECTED_ABI_VERSION};

/// Converts a Rust string into the UTF-16 buffer LoadLibraryW expects.
pub(crate) fn to_utf16(text: &str) -> Vec<u16> {
    use std::os::windows::ffi::OsStrExt;
    std::ffi::OsStr::new(text)
        .encode_wide()
        .chain(std::iter::once(0))
        .collect()
}

/// One-line human-readable bridge summary for the Settings page status card.
pub fn summary_line(status: &BridgeStatus) -> String {
    let mode = if status.portable_mode { "便携模式" } else { "用户配置" };
    format!(
        "核心桥已连接 (ABI {}) · {} · {}",
        status.abi_version, mode, status.config_path
    )
}

/// Status line when the DLL is not available.
pub fn unavailable_line() -> String {
    match crate::bridge::error() {
        Some(crate::bridge::BridgeError::LibraryMissing) => {
            "核心桥未找到：Magpie.Bridge.dll 不在程序目录，界面功能不受影响".into()
        }
        Some(crate::bridge::BridgeError::AbiMismatch) => {
            format!("核心桥版本不匹配：需要 ABI {}", EXPECTED_ABI_VERSION)
        }
        Some(crate::bridge::BridgeError::InitFailed) => {
            "核心桥初始化失败，详见 logs/magpie.log".into()
        }
        None => "核心桥就绪".into(),
    }
}
