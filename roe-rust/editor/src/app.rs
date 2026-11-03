use crate::ui::{asset_browser, hierarchy, inspector, omniscript_view, viewport, viewport::ViewportMode};
use eframe::egui;
use roe_engine::scene::Scene;

pub struct EditorApp {
    scene: Scene,
    selected_object_id: Option<u64>,
    viewport_mode: ViewportMode,
    omniscript_state: omniscript_view::OmniScriptState,
}

impl EditorApp {
    pub fn new(_cc: &eframe::CreationContext<'_>) -> Self {
        Self {
            scene: Scene::create_default_scene(),
            selected_object_id: Some(3), // default select Player
            viewport_mode: ViewportMode::View3D,
            omniscript_state: omniscript_view::OmniScriptState::default(),
        }
    }
}

impl eframe::App for EditorApp {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        egui::TopBottomPanel::top("menu_bar").show(ctx, |ui| {
            egui::menu::bar(ui, |ui| {
                ui.menu_button("File", |ui| {
                    if ui.button("Save Scene (.roscene)").clicked() {
                        let _ = self.scene.save_to_file("SampleScene.roscene");
                        ui.close_menu();
                    }
                });
                ui.label(" |  Real Omni Engine v0.1 — Less Bloat. More Graphics.");
            });
        });

        egui::SidePanel::left("hierarchy_panel").resizable(true).default_width(220.0).show(ctx, |ui| {
            hierarchy::render(ui, &mut self.scene, &mut self.selected_object_id);
        });

        egui::SidePanel::right("inspector_panel").resizable(true).default_width(280.0).show(ctx, |ui| {
            inspector::render(ui, &mut self.scene, self.selected_object_id);
        });

        egui::TopBottomPanel::bottom("bottom_panel").resizable(true).default_height(160.0).show(ctx, |ui| {
            ui.collapsing("OmniScript Pipeline View", |ui| {
                omniscript_view::render(ui, &mut self.omniscript_state);
            });
            ui.separator();
            asset_browser::render(ui);
        });

        egui::CentralPanel::default().show(ctx, |ui| {
            viewport::render(ui, &mut self.viewport_mode);
        });
    }
}
