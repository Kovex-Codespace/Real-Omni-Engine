#[derive(Debug, Clone, PartialEq)]
pub enum Expr {
    Number(f64),
    String(String),
    PropertyAccess { entity: String, property: String },
}

#[derive(Debug, Clone, PartialEq)]
pub enum ConditionOp {
    Below,
    Above,
    Equal,
}

#[derive(Debug, Clone, PartialEq)]
pub struct Condition {
    pub left: Expr,
    pub op: ConditionOp,
    pub right: Expr,
}

#[derive(Debug, Clone, PartialEq)]
pub enum Statement {
    Assign { entity: String, property: String, value: Expr },
    If { condition: Condition, then_body: Vec<Statement> },
    Show(Expr),
}

#[derive(Debug, Clone, PartialEq)]
pub struct Program {
    pub statements: Vec<Statement>,
}
