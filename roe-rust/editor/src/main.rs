mod app;
mod ui;

use app::EditorApp;
use eframe::egui;

fn main() -> eframe::Result<()> {
    env_logger::init();

    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([1280.0, 720.0])
            .with_title("Real Omni Engine Editor - v0.1 (Foundation)"),
        ..Default::default()
    };

    eframe::run_native(
        "Real Omni Engine Editor",
        options,
        Box::new(|cc| Ok(Box::new(EditorApp::new(cc)))),
    )
}
