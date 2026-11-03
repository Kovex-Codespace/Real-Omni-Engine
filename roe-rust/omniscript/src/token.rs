#[derive(Debug, Clone, PartialEq)]
pub enum TokenKind {
    If,
    Is,
    Below,
    Above,
    Show,
    Possessive, // 's
    Ident(String),
    StringLiteral(String),
    NumberLiteral(f64),
    Newline,
    Eof,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Token {
    pub kind: TokenKind,
    pub line: usize,
}
