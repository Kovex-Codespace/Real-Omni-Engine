use eframe::egui;

pub fn render(ui: &mut egui::Ui) {
    ui.heading("Asset Browser");
    ui.separator();
    ui.horizontal(|ui| {
        ui.label("📁 assets/");
        ui.button("📄 SampleScene.roscene");
        ui.button("📜 PlayerMovement.omni");
    });
}
