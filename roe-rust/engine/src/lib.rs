//! # Real Omni Engine (ROE) Core
//! "Less Bloat. More Graphics."

pub mod application;
pub mod game_object;
pub mod math;
pub mod scene;
pub mod transform;

pub use application::{AppConfig, EngineContext, EngineState};
pub use game_object::GameObject;
pub use scene::{Scene, SceneError};
pub use transform::Transform;

pub fn version() -> &'static str {
    env!("CARGO_PKG_VERSION")
}
