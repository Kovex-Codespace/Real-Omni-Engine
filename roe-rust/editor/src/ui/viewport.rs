use eframe::egui;

#[derive(Debug, PartialEq, Eq)]
pub enum ViewportMode {
    View2D,
    View3D,
}

pub fn render(ui: &mut egui::Ui, mode: &mut ViewportMode) {
    ui.horizontal(|ui| {
        ui.heading("Viewport");
        ui.separator();
        ui.selectable_value(mode, ViewportMode::View3D, "3D View");
        ui.selectable_value(mode, ViewportMode::View2D, "2D View");
    });
    ui.separator();

    let (rect, _) = ui.allocate_exact_size(ui.available_size(), egui::Sense::hover());
    let painter = ui.painter_at(rect);
    painter.rect_filled(rect, 4.0, egui::Color32::from_rgb(25, 27, 30));

    let label = match mode {
        ViewportMode::View3D => "[3D Viewport - Perspective Grid Ready]",
        ViewportMode::View2D => "[2D Viewport - Orthographic Canvas Ready]",
    };
    painter.text(
        rect.center(),
        egui::Align2::CENTER_CENTER,
        label,
        egui::FontId::proportional(18.0),
        egui::Color32::from_rgb(120, 140, 160),
    );
}
