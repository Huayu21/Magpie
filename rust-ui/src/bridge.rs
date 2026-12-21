//! FFI loader for Magpie.Bridge.dll.
//!
//! The DLL is resolved next to Magpie.exe at runtime. Everything is weakly
//! linked: when the DLL is missing or older than the ABI the host expects,
//! the UI stays fully functional and the bridge status simply reports
//! "unavailable". This keeps the front-end shippable while the C++ side
//! evolves.

use std::ffi::c_void;
use std::sync::OnceLock;

pub const BRIDGE_DLL_NAME: &str = "Magpie.Bridge.dll";
/// ABI contract this host speaks. The DLL must report the same version.
pub const EXPECTED_ABI_VERSION: i32 = 1;

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum BridgeError {
    /// Magpie.Bridge.dll is not next to the executable.
    LibraryMissing,
    /// The DLL exists but does not speak ABI version 1 (or exports are broken).
    AbiMismatch,
    /// Initialize() failed inside the bridge (see its log for details).
    InitFailed,
}

impl std::fmt::Display for BridgeError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            BridgeError::LibraryMissing => write!(f, "{BRIDGE_DLL_NAME} not found"),
            BridgeError::AbiMismatch => write!(f, "{BRIDGE_DLL_NAME} ABI mismatch"),
            BridgeError::InitFailed => write!(f, "bridge initialization failed"),
        }
    }
}

#[derive(Debug, Clone)]
pub struct BridgeStatus {
    pub abi_version: i32,
    pub config_path: String,
    pub config_exists: bool,
    pub config_bytes: u64,
    pub config_valid: bool,
    pub portable_mode: bool,
    pub log_path: String,
}

type AbiVersionFn = unsafe extern "system" fn() -> i32;
type InitializeFn = unsafe extern "system" fn() -> bool;
type FreeStringFn = unsafe extern "system" fn(*const u8);
type ConfigPathFn = unsafe extern "system" fn() -> *const u8;
type ReadConfigFn = unsafe extern "system" fn() -> *const u8;
type ValidateConfigFn = unsafe extern "system" fn(*const u8) -> bool;
type WriteConfigFn = unsafe extern "system" fn(*const u8) -> bool;
type StatusJsonFn = unsafe extern "system" fn() -> *const u8;
type EffectsJsonFn = unsafe extern "system" fn(*const u8) -> *const u8;

struct Bridge {
    _library: windows_dll::LoadedLibrary,
    abi_version: AbiVersionFn,
    initialize: InitializeFn,
    free_string: FreeStringFn,
    config_path: ConfigPathFn,
    read_config: ReadConfigFn,
    validate_config: ValidateConfigFn,
    write_config: WriteConfigFn,
    status_json: StatusJsonFn,
    effects_json: EffectsJsonFn,
}

// Minimal LoadLibraryW/GetProcAddress wrapper so the host stays free of any
// external winapi dependency (Slint/winit already bring the needed bindings,
// but a private helper keeps this module self-contained and testable).
mod windows_dll {
    use std::ffi::c_void;

    // The handle is a process-wide module reference (LoadLibraryW is
    // ref-counted and thread-safe); safe to share across threads.
    pub struct LoadedLibrary(*mut c_void);

    unsafe impl Send for LoadedLibrary {}
    unsafe impl Sync for LoadedLibrary {}

    impl LoadedLibrary {
        pub fn load(name_utf16: &[u16]) -> Result<Self, ()> {
            #[link(name = "kernel32")]
            unsafe extern "system" {
                fn LoadLibraryW(name: *const u16) -> *mut c_void;
            }
            let handle = unsafe { LoadLibraryW(name_utf16.as_ptr()) };
            if handle.is_null() {
                Err(())
            } else {
                Ok(LoadedLibrary(handle))
            }
        }

        pub fn proc_address(&self, name: &str) -> Result<*const c_void, ()> {
            #[link(name = "kernel32")]
            unsafe extern "system" {
                fn GetProcAddress(module: *mut c_void, name: *const u8) -> *const c_void;
            }
            let mut name_bytes = name.as_bytes().to_vec();
            name_bytes.push(0);
            let addr = unsafe { GetProcAddress(self.0, name_bytes.as_ptr()) };
            if addr.is_null() {
                Err(())
            } else {
                Ok(addr)
            }
        }
    }
}

static BRIDGE: OnceLock<Result<Bridge, BridgeError>> = OnceLock::new();

fn resolve() -> Result<&'static Bridge, BridgeError> {
    // get_or_init's closure may return Err; map a shared error reference to an
    // owned clone so callers match on values, not references.
    BRIDGE.get_or_init(|| {
        let name_utf16: Vec<u16> = crate::bridge_glue::to_utf16(BRIDGE_DLL_NAME);
        let library = match windows_dll::LoadedLibrary::load(&name_utf16) {
            Ok(lib) => lib,
            Err(_) => return Err(BridgeError::LibraryMissing),
        };

        macro_rules! symbol {
            ($name:literal, $ty:ty) => {
                match library.proc_address($name) {
                    Ok(addr) => unsafe { std::mem::transmute::<*const c_void, $ty>(addr) },
                    Err(_) => return Err(BridgeError::AbiMismatch),
                }
            };
        }

        // Resolve every symbol before moving the library handle into the
        // struct (macros borrow `library` here, so this must come first).
        let abi_version: AbiVersionFn = symbol!("magpie_bridge_abi_version", AbiVersionFn);
        // Version gate before anything else runs.
        if unsafe { abi_version() } != EXPECTED_ABI_VERSION {
            return Err(BridgeError::AbiMismatch);
        }
        let initialize: InitializeFn = symbol!("magpie_bridge_initialize", InitializeFn);
        let free_string: FreeStringFn = symbol!("magpie_bridge_free_string", FreeStringFn);
        let config_path: ConfigPathFn = symbol!("magpie_bridge_config_path", ConfigPathFn);
        let read_config: ReadConfigFn = symbol!("magpie_bridge_read_config", ReadConfigFn);
        let validate_config: ValidateConfigFn = symbol!("magpie_bridge_validate_config", ValidateConfigFn);
        let write_config: WriteConfigFn = symbol!("magpie_bridge_write_config", WriteConfigFn);
        let status_json: StatusJsonFn = symbol!("magpie_bridge_status_json", StatusJsonFn);
        let effects_json: EffectsJsonFn = symbol!("magpie_bridge_effects_json", EffectsJsonFn);

        Ok(Bridge {
            _library: library,
            abi_version,
            initialize,
            free_string,
            config_path,
            read_config,
            validate_config,
            write_config,
            status_json,
            effects_json,
        })
    })
    .as_ref()
    .map_err(|e| e.clone())
}

fn take_string(bridge: &Bridge, raw: *const u8) -> Option<String> {
    if raw.is_null() {
        return None;
    }
    // The string lives in bridge-owned storage; copy it, then release.
    let len = unsafe { strlen(raw) };
    let bytes = unsafe { std::slice::from_raw_parts(raw, len) };
    let text = String::from_utf8_lossy(bytes).into_owned();
    unsafe { (bridge.free_string)(raw) };
    Some(text)
}

unsafe fn strlen(mut p: *const u8) -> usize {
    let mut len = 0usize;
    while *p != 0 {
        len += 1;
        p = p.add(1);
    }
    len
}

/// True when Magpie.Bridge.dll is present and speaks the expected ABI.
pub fn is_available() -> bool {
    matches!(resolve(), Ok(_))
}

pub fn error() -> Option<BridgeError> {
    resolve().err()
}

/// Runs bridge initialization once; later calls return the first result.
pub fn initialize() -> Result<(), BridgeError> {
    match resolve() {
        Ok(bridge) => {
            if unsafe { (bridge.initialize)() } {
                Ok(())
            } else {
                Err(BridgeError::InitFailed)
            }
        }
        Err(e) => Err(e),
    }
}

pub fn config_path() -> Option<String> {
    let bridge = resolve().ok()?;
    let raw = unsafe { (bridge.config_path)() };
    take_string(bridge, raw)
}

pub fn read_config() -> Option<String> {
    let bridge = resolve().ok()?;
    let raw = unsafe { (bridge.read_config)() };
    take_string(bridge, raw)
}

pub fn validate_config(json: &str) -> bool {
    let bridge = match resolve() {
        Ok(b) => b,
        Err(_) => return false,
    };
    let mut with_nul = json.as_bytes().to_vec();
    with_nul.push(0);
    unsafe { (bridge.validate_config)(with_nul.as_ptr()) }
}

pub fn write_config(json: &str) -> bool {
    let bridge = match resolve() {
        Ok(b) => b,
        Err(_) => return false,
    };
    let mut with_nul = json.as_bytes().to_vec();
    with_nul.push(0);
    unsafe { (bridge.write_config)(with_nul.as_ptr()) }
}

/// Returns the localized effect catalog snapshot (slim modules + interfaces).
pub fn effects_json(language: &str) -> Option<String> {
    let bridge = resolve().ok()?;
    let mut with_nul = language.as_bytes().to_vec();
    with_nul.push(0);
    let raw = unsafe { (bridge.effects_json)(with_nul.as_ptr()) };
    take_string(bridge, raw)
}

/// Parses magpie_bridge_status_json into a typed snapshot.
pub fn status() -> Option<BridgeStatus> {
    let bridge = resolve().ok()?;
    let raw = unsafe { (bridge.status_json)() };
    let json = take_string(bridge, raw)?;

    // Tiny struct snapshot without pulling serde in: the status object is
    // flat and fully controlled by the bridge, so scoped matching suffices.
    fn field_str(json: &str, key: &str) -> Option<String> {
        let needle = format!("\"{key}\":\"");
        let start = json.find(&needle)? + needle.len();
        let mut out = String::new();
        let mut chars = json[start..].chars();
        while let Some(c) = chars.next() {
            match c {
                '\\' => {
                    match chars.next()? {
                        'n' => out.push('\n'),
                        'r' => out.push('\r'),
                        't' => out.push('\t'),
                        other => out.push(other),
                    }
                }
                '"' => return Some(out),
                other => out.push(other),
            }
        }
        None
    }
    fn field_bool(json: &str, key: &str) -> Option<bool> {
        let needle = format!("\"{key}\":");
        let start = json.find(&needle)? + needle.len();
        let rest = &json[start..];
        if rest.starts_with("true") {
            Some(true)
        } else if rest.starts_with("false") {
            Some(false)
        } else {
            None
        }
    }
    fn field_num(json: &str, key: &str) -> Option<u64> {
        let needle = format!("\"{key}\":");
        let start = json.find(&needle)? + needle.len();
        let rest = &json[start..];
        let digits: String = rest.chars().take_while(|c| c.is_ascii_digit()).collect();
        digits.parse().ok()
    }

    Some(BridgeStatus {
        abi_version: field_num(&json, "abiVersion")? as i32,
        config_path: field_str(&json, "configPath")?,
        config_exists: field_bool(&json, "configExists")?,
        config_bytes: field_num(&json, "configBytes").unwrap_or(0),
        config_valid: field_bool(&json, "configValid")?,
        portable_mode: field_bool(&json, "portableMode")?,
        log_path: field_str(&json, "logPath").unwrap_or_default(),
    })
}
