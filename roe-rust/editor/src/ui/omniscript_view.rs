use eframe::egui;
use omniscript::OmniCompiler;

pub struct OmniScriptState {
    pub source: String,
    pub generated: String,
}

impl Default for OmniScriptState {
    fn default() -> Self {
        Self {
            source: "player's hp is 100\nplayer's name is \"ROE\"\n\nif player's hp is below 10\n    show \"Low HP!\"".to_string(),
            generated: String::new(),
        }
    }
}

pub fn render(ui: &mut egui::Ui, state: &mut OmniScriptState) {
    ui.heading("OmniScript Native Compiler Pipeline");
    ui.separator();

    ui.columns(2, |cols| {
        cols[0].label("OmniScript Source:");
        cols[0].text_edit_multiline(&mut state.source);
        if cols[0].button("Transpile to Native Rust").clicked() {
            match OmniCompiler::compile_to_rust(&state.source) {
                Ok(code) => state.generated = code,
                Err(err) => state.generated = format!("Error: {}", err),
            }
        }

        cols[1].label("Generated Rust Source (Compiled to Native):");
        cols[1].text_edit_multiline(&mut state.generated);
    });
}
