pub mod ast;
pub mod codegen;
pub mod lexer;
pub mod parser;
pub mod token;

use lexer::Lexer;
use parser::Parser;
use codegen::CodeGenerator;

pub struct OmniCompiler;

impl OmniCompiler {
    pub fn compile_to_rust(source: &str) -> Result<String, String> {
        let mut lexer = Lexer::new(source);
        let tokens = lexer.tokenize()?;
        let mut parser = Parser::new(tokens);
        let program = parser.parse()?;
        Ok(CodeGenerator::generate_rust(&program))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_compile_pipeline() {
        let code = r#"
player's hp is 100
player's name is "ROE"

if player's hp is below 10
    show "Low HP!"
"#;
        let generated = OmniCompiler::compile_to_rust(code).expect("Compilation failed");
        assert!(generated.contains("let mut player_hp = 100.0000f64;"));
        assert!(generated.contains("let mut player_name = \"ROE\".to_string();"));
        assert!(generated.contains("if player_hp < 10.0000 {"));
        assert!(generated.contains("println!(\"Low HP!\");"));
    }
}
