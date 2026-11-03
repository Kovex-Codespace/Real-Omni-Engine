#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum EngineState {
    Uninitialized,
    Running,
    Stopped,
}

#[derive(Debug, Clone)]
pub struct AppConfig {
    pub title: String,
    pub width: u32,
    pub height: u32,
}

impl Default for AppConfig {
    fn default() -> Self {
        Self {
            title: "Real Omni Engine".to_string(),
            width: 1280,
            height: 720,
        }
    }
}

pub struct EngineContext {
    pub config: AppConfig,
    pub state: EngineState,
}

impl EngineContext {
    pub fn new(config: AppConfig) -> Self {
        Self {
            config,
            state: EngineState::Uninitialized,
        }
    }

    pub fn initialize(&mut self) {
        self.state = EngineState::Running;
    }
}
