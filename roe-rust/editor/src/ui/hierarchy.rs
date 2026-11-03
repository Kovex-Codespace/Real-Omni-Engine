use eframe::egui;
use roe_engine::scene::Scene;

pub fn render(ui: &mut egui::Ui, scene: &mut Scene, selected_id: &mut Option<u64>) {
    ui.heading("Hierarchy");
    ui.separator();

    for obj in &scene.root_objects {
        let is_selected = Some(obj.id) == *selected_id;
        if ui.selectable_label(is_selected, format!("📦 {}", obj.name)).clicked() {
            *selected_id = Some(obj.id);
        }
    }
}
