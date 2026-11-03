use eframe::egui;
use roe_engine::scene::Scene;

pub fn render(ui: &mut egui::Ui, scene: &mut Scene, selected_id: Option<u64>) {
    ui.heading("Inspector");
    ui.separator();

    if let Some(id) = selected_id {
        if let Some(obj) = scene.find_object_mut(id) {
            ui.horizontal(|ui| {
                ui.label("Name:");
                ui.text_edit_singleline(&mut obj.name);
            });
            ui.checkbox(&mut obj.active, "Active");

            ui.collapsing("Transform", |ui| {
                ui.label("Position:");
                ui.horizontal(|ui| {
                    ui.add(egui::DragValue::new(&mut obj.transform.translation.x).prefix("X: "));
                    ui.add(egui::DragValue::new(&mut obj.transform.translation.y).prefix("Y: "));
                    ui.add(egui::DragValue::new(&mut obj.transform.translation.z).prefix("Z: "));
                });

                let mut euler = obj.transform.rotation_euler_degrees();
                ui.label("Rotation (Euler Deg):");
                let mut changed = false;
                ui.horizontal(|ui| {
                    changed |= ui.add(egui::DragValue::new(&mut euler.x).prefix("X: ")).changed();
                    changed |= ui.add(egui::DragValue::new(&mut euler.y).prefix("Y: ")).changed();
                    changed |= ui.add(egui::DragValue::new(&mut euler.z).prefix("Z: ")).changed();
                });
                if changed {
                    obj.transform.set_rotation_euler_degrees(euler);
                }

                ui.label("Scale:");
                ui.horizontal(|ui| {
                    ui.add(egui::DragValue::new(&mut obj.transform.scale.x).prefix("X: "));
                    ui.add(egui::DragValue::new(&mut obj.transform.scale.y).prefix("Y: "));
                    ui.add(egui::DragValue::new(&mut obj.transform.scale.z).prefix("Z: "));
                });
            });
        }
    } else {
        ui.label("Select a GameObject to inspect properties.");
    }
}
