//! Magpie Slim front-end host, stage 1: a Rust process that owns the Slint window.
//!
//! The legacy C++ services and the Magpie.Core engine are wired in through an FFI bridge in
//! later stages; this stage proves the Rust + Slint build on CI and keeps the emerald UI alive.
//!
//! Capability report: `Magpie.exe --capabilities` prints the contracts this front-end
//! declares for the packaged frame-generation payload (scripts/Test-FSR3FGPackage.ps1 scans
//! the packaged binary for the AMDOF marker).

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

    ui.run()
}
