//! Magpie Slim front-end host.
//!
//! Stage 2: the Rust process owns the Slint window and talks to the C++ core
//! through Magpie.Bridge.dll (weak runtime dependency — see bridge.rs).
//!
//! Capability report: `Magpie.exe --capabilities` prints the contracts this front-end
//! declares for the packaged frame-generation payload (scripts/Test-FSR3FGPackage.ps1 scans
//! the packaged binary for the AMDOF marker).

mod bridge;
mod bridge_glue;

slint::include_modules!();

/// Contract marker required by the FSR3-FG payload: the frame-generation backend expects
/// the AMDOF (AMD optical-flow) v1 provider. Kept as a `pub static` string so the linker
/// always retains it in the binary's read-only data.
pub const AMDOF_CAPABILITY_MARKER: &str = "AMDOF capability v1: FSR3-FG required input";

fn print_capabilities() {
    println!(
        "Magpie slim front-end (Rust + Slint) {}",
        env!("CARGO_PKG_VERSION")
    );
    println!("{AMDOF_CAPABILITY_MARKER}");
}

fn main() -> Result<(), slint::PlatformError> {
    if std::env::args().skip(1).any(|arg| arg == "--capabilities") {
        print_capabilities();
        return Ok(());
    }

    let ui = AppWindow::new()?;

    // The custom title bar draws its own caption buttons; they are routed to the window here.
    let ui_weak = ui.as_weak();
    ui.on_caption_action(move |action| {
        let Some(ui) = ui_weak.upgrade() else {
            return;
        };
        let window = ui.window();
        match action {
            0 => window.set_minimized(true),
            1 => {
                let maximized = !window.is_maximized();
                window.set_maximized(maximized);
                ui.set_win_maximized(maximized);
            }
            _ => {
                let _ = ui.hide();
            }
        }
    });

    // Settings page: bring in the core-bridge status.
    {
        let ui_for_refresh = ui.as_weak();
        ui.on_refresh_bridge(move || {
            let Some(ui) = ui_for_refresh.upgrade() else {
                return;
            };
        let _ = bridge::initialize();
        let Some(status) = bridge::status() else {
            ui.set_bridge_ok(false);
            ui.set_bridge_line(bridge_glue::unavailable_line().into());
            ui.set_status_json(slint::SharedString::new());
            return;
        };
        ui.set_bridge_ok(true);
        ui.set_bridge_line(bridge_glue::summary_line(&status).into());
        ui.set_status_json(
            format!(
                "abiVersion={} configExists={} configBytes={} configValid={} portableMode={}\n{}",
                status.abi_version,
                status.config_exists,
                status.config_bytes,
                status.config_valid,
                status.portable_mode,
                status.config_path
            )
            .into(),
        );
        });
    }

    ui.run()
}
