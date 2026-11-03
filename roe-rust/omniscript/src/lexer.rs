use crate::token::{Token, TokenKind};

pub struct Lexer<'a> {
    chars: std::iter::Peekable<std::str::Chars<'a>>,
    line: usize,
}

impl<'a> Lexer<'a> {
    pub fn new(source: &'a str) -> Self {
        Self {
            chars: source.chars().peekable(),
            line: 1,
        }
    }

    pub fn tokenize(&mut self) -> Result<Vec<Token>, String> {
        let mut tokens = Vec::new();
        while let Some(&c) = self.chars.peek() {
            match c {
                ' ' | '\t' | '\r' => {
                    self.chars.next();
                }
                '\n' => {
                    tokens.push(Token { kind: TokenKind::Newline, line: self.line });
                    self.line += 1;
                    self.chars.next();
                }
                '\'' => {
                    self.chars.next();
                    if let Some('s') = self.chars.peek() {
                        self.chars.next();
                        tokens.push(Token { kind: TokenKind::Possessive, line: self.line });
                    } else {
                        return Err(format!("Line {}: Expected 's after apostrophe", self.line));
                    }
                }
                '"' => {
                    self.chars.next();
                    let mut s = String::new();
                    while let Some(&inner) = self.chars.peek() {
                        if inner == '"' {
                            self.chars.next();
                            break;
                        }
                        s.push(inner);
                        self.chars.next();
                    }
                    tokens.push(Token { kind: TokenKind::StringLiteral(s), line: self.line });
                }
                '0'..='9' => {
                    let mut num_str = String::new();
                    while let Some(&inner) = self.chars.peek() {
                        if inner.is_ascii_digit() || inner == '.' {
                            num_str.push(inner);
                            self.chars.next();
                        } else {
                            break;
                        }
                    }
                    let num = num_str.parse::<f64>().map_err(|e| format!("Line {}: {}", self.line, e))?;
                    tokens.push(Token { kind: TokenKind::NumberLiteral(num), line: self.line });
                }
                c if c.is_alphabetic() || c == '_' => {
                    let mut ident = String::new();
                    while let Some(&inner) = self.chars.peek() {
                        if inner.is_alphanumeric() || inner == '_' {
                            ident.push(inner);
                            self.chars.next();
                        } else {
                            break;
                        }
                    }
                    let kind = match ident.as_str() {
                        "if" => TokenKind::If,
                        "is" => TokenKind::Is,
                        "below" => TokenKind::Below,
                        "above" => TokenKind::Above,
                        "show" => TokenKind::Show,
                        _ => TokenKind::Ident(ident),
                    };
                    tokens.push(Token { kind, line: self.line });
                }
                unknown => return Err(format!("Line {}: Unexpected character '{}'", self.line, unknown)),
            }
        }
        tokens.push(Token { kind: TokenKind::Eof, line: self.line });
        Ok(tokens)
    }
}
