//! Magpie Slim front-end host, stage 1: a Rust process that owns the Slint window.
//!
//! The legacy C++ services and the Magpie.Core engine are wired in through an FFI bridge in
//! later stages; this stage proves the Rust + Slint build on CI and keeps the emerald UI alive.

slint::include_modules!();

fn main() -> Result<(), slint::PlatformError> {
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
