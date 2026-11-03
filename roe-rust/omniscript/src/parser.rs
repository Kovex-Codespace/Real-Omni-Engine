use crate::ast::*;
use crate::token::{Token, TokenKind};

pub struct Parser {
    tokens: Vec<Token>,
    pos: usize,
}

impl Parser {
    pub fn new(tokens: Vec<Token>) -> Self {
        Self { tokens, pos: 0 }
    }

    fn peek(&self) -> &TokenKind {
        &self.tokens.get(self.pos).map(|t| &t.kind).unwrap_or(&TokenKind::Eof)
    }

    fn advance(&mut self) -> TokenKind {
        let kind = self.peek().clone();
        if self.pos < self.tokens.len() {
            self.pos += 1;
        }
        kind
    }

    fn skip_newlines(&mut self) {
        while matches!(self.peek(), TokenKind::Newline) {
            self.advance();
        }
    }

    pub fn parse(&mut self) -> Result<Program, String> {
        let mut statements = Vec::new();
        self.skip_newlines();

        while !matches!(self.peek(), TokenKind::Eof) {
            statements.push(self.parse_statement()?);
            self.skip_newlines();
        }

        Ok(Program { statements })
    }

    fn parse_statement(&mut self) -> Result<Statement, String> {
        match self.peek() {
            TokenKind::If => self.parse_if(),
            TokenKind::Show => self.parse_show(),
            TokenKind::Ident(_) => self.parse_assignment(),
            other => Err(format!("Unexpected token in statement: {:?}", other)),
        }
    }

    fn parse_assignment(&mut self) -> Result<Statement, String> {
        let entity = match self.advance() {
            TokenKind::Ident(id) => id,
            _ => unreachable!(),
        };

        if self.advance() != TokenKind::Possessive {
            return Err("Expected \"'s\" after entity".to_string());
        }

        let property = match self.advance() {
            TokenKind::Ident(prop) => prop,
            _ => return Err("Expected property name".to_string()),
        };

        if self.advance() != TokenKind::Is {
            return Err("Expected \"is\" in assignment".to_string());
        }

        let value = self.parse_expr()?;
        Ok(Statement::Assign { entity, property, value })
    }

    fn parse_show(&mut self) -> Result<Statement, String> {
        self.advance(); // consume show
        let expr = self.parse_expr()?;
        Ok(Statement::Show(expr))
    }

    fn parse_if(&mut self) -> Result<Statement, String> {
        self.advance(); // consume if

        let left = self.parse_expr()?;
        if self.advance() != TokenKind::Is {
            return Err("Expected \"is\" after condition subject".to_string());
        }

        let op = match self.advance() {
            TokenKind::Below => ConditionOp::Below,
            TokenKind::Above => ConditionOp::Above,
            _ => ConditionOp::Equal,
        };

        let right = self.parse_expr()?;
        self.skip_newlines();

        let mut then_body = Vec::new();
        then_body.push(self.parse_statement()?);

        Ok(Statement::If {
            condition: Condition { left, op, right },
            then_body,
        })
    }

    fn parse_expr(&mut self) -> Result<Expr, String> {
        match self.advance() {
            TokenKind::NumberLiteral(n) => Ok(Expr::Number(n)),
            TokenKind::StringLiteral(s) => Ok(Expr::String(s)),
            TokenKind::Ident(id) => {
                if matches!(self.peek(), TokenKind::Possessive) {
                    self.advance(); // consume 's
                    if let TokenKind::Ident(prop) = self.advance() {
                        Ok(Expr::PropertyAccess { entity: id, property: prop })
                    } else {
                        Err("Expected property name after 's".to_string())
                    }
                } else {
                    Err(format!("Bare identifier \"{}\" is not an expression", id))
                }
            }
            other => Err(format!("Expected expression, got {:?}", other)),
        }
    }
}
