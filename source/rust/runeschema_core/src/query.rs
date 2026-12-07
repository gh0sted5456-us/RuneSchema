//! Unified boolean search expression parser & matcher shared by RuneSchema and Helpy.
//! Supports: implicit AND, OR / |, NOT / - / !, parentheses (...), and "quoted phrases".

#[derive(Debug, Clone, PartialEq, Eq)]
enum Token {
    Term(String),
    Or,
    Not,
    LParen,
    RParen,
}

#[derive(Debug, Clone, PartialEq, Eq)]
enum Expr {
    Term(String),
    Not(Box<Expr>),
    And(Vec<Expr>),
    Or(Vec<Expr>),
}

#[derive(Debug, Clone)]
pub struct QueryExpr {
    root: Option<Expr>,
    plain: bool,
}

impl QueryExpr {
    pub fn parse(input: &str) -> Self {
        let tokens = tokenize(input);
        if tokens.is_empty() {
            return Self {
                root: None,
                plain: true,
            };
        }
        let plain = tokens.iter().all(|t| matches!(t, Token::Term(_)));
        let mut pos = 0;
        let root = parse_or(&tokens, &mut pos);
        Self { root, plain }
    }

    pub fn is_empty(&self) -> bool {
        self.root.is_none()
    }

    pub fn is_plain(&self) -> bool {
        self.plain
    }

    /// Matches against an already-lowercased or raw haystack (case-insensitive).
    pub fn matches(&self, haystack: &str) -> bool {
        let Some(root) = &self.root else {
            return true;
        };
        let lower = haystack.to_lowercase();
        eval(root, &lower)
    }

    /// Matches against a pre-lowercased haystack without extra allocation.
    pub fn matches_lower(&self, lower_haystack: &str) -> bool {
        let Some(root) = &self.root else {
            return true;
        };
        eval(root, lower_haystack)
    }
}

fn tokenize(input: &str) -> Vec<Token> {
    let mut out = Vec::new();
    let chars: Vec<char> = input.chars().collect();
    let mut i = 0;
    while i < chars.len() {
        let c = chars[i];
        if c.is_whitespace() {
            i += 1;
            continue;
        }
        if c == '(' {
            out.push(Token::LParen);
            i += 1;
            continue;
        }
        if c == ')' {
            out.push(Token::RParen);
            i += 1;
            continue;
        }
        if c == '|' {
            out.push(Token::Or);
            i += 1;
            continue;
        }
        if c == '"' {
            i += 1;
            let mut phrase = String::new();
            while i < chars.len() && chars[i] != '"' {
                phrase.push(chars[i]);
                i += 1;
            }
            if i < chars.len() && chars[i] == '"' {
                i += 1;
            }
            let norm = phrase.trim().to_lowercase();
            if !norm.is_empty() {
                out.push(Token::Term(norm));
            }
            continue;
        }
        if (c == '-' || c == '!') && i + 1 < chars.len() && !chars[i + 1].is_whitespace() {
            out.push(Token::Not);
            i += 1;
            continue;
        }
        let mut word = String::new();
        while i < chars.len()
            && !chars[i].is_whitespace()
            && !matches!(chars[i], '(' | ')' | '|' | '"')
        {
            word.push(chars[i]);
            i += 1;
        }
        if word.eq_ignore_ascii_case("OR") {
            out.push(Token::Or);
        } else if word.eq_ignore_ascii_case("AND") {
            // Implicit AND between adjacent expressions
        } else if word.eq_ignore_ascii_case("NOT") {
            out.push(Token::Not);
        } else {
            let norm = word.to_lowercase();
            if !norm.is_empty() {
                out.push(Token::Term(norm));
            }
        }
    }
    out
}

fn parse_or(tokens: &[Token], pos: &mut usize) -> Option<Expr> {
    let mut parts = Vec::new();
    if let Some(first) = parse_and(tokens, pos) {
        parts.push(first);
    }
    while *pos < tokens.len() && tokens[*pos] == Token::Or {
        *pos += 1;
        if let Some(next) = parse_and(tokens, pos) {
            parts.push(next);
        }
    }
    match parts.len() {
        0 => None,
        1 => parts.into_iter().next(),
        _ => Some(Expr::Or(parts)),
    }
}

fn parse_and(tokens: &[Token], pos: &mut usize) -> Option<Expr> {
    let mut parts = Vec::new();
    while *pos < tokens.len() {
        match tokens[*pos] {
            Token::Or | Token::RParen => break,
            _ => {
                if let Some(expr) = parse_unary(tokens, pos) {
                    parts.push(expr);
                } else {
                    break;
                }
            }
        }
    }
    match parts.len() {
        0 => None,
        1 => parts.into_iter().next(),
        _ => Some(Expr::And(parts)),
    }
}

fn parse_unary(tokens: &[Token], pos: &mut usize) -> Option<Expr> {
    if *pos >= tokens.len() {
        return None;
    }
    if tokens[*pos] == Token::Not {
        *pos += 1;
        return parse_unary(tokens, pos).map(|e| Expr::Not(Box::new(e)));
    }
    if tokens[*pos] == Token::LParen {
        *pos += 1;
        let inner = parse_or(tokens, pos);
        if *pos < tokens.len() && tokens[*pos] == Token::RParen {
            *pos += 1;
        }
        return inner;
    }
    if let Token::Term(ref s) = tokens[*pos] {
        let term = s.clone();
        *pos += 1;
        return Some(Expr::Term(term));
    }
    *pos += 1;
    None
}

fn eval(expr: &Expr, lower_haystack: &str) -> bool {
    match expr {
        Expr::Term(t) => lower_haystack.contains(t.as_str()),
        Expr::Not(inner) => !eval(inner, lower_haystack),
        Expr::And(parts) => parts.iter().all(|p| eval(p, lower_haystack)),
        Expr::Or(parts) => parts.iter().any(|p| eval(p, lower_haystack)),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn matches_vanilla_fire_rune_and_phrases() {
        let q = QueryExpr::parse("fire rune");
        assert!(q.is_plain());
        assert!(q.matches("/Game/Gameplay/Items/Runes/ITEM_Rune_Fire.ITEM_Rune_Fire Fire Rune"));
        assert!(!q.matches("/Game/Gameplay/Items/Runes/ITEM_Rune_Air.ITEM_Rune_Air Air Rune"));

        let phrase = QueryExpr::parse("\"fire rune\"");
        assert!(phrase.matches("Fire Rune (Consumable)"));
        assert!(!phrase.matches("Rune of Fire"));
    }

    #[test]
    fn matches_boolean_or_not_and_parens() {
        let q = QueryExpr::parse("(fire OR water) rune -modded");
        assert!(!q.is_plain());
        assert!(q.matches("Fire Rune vanilla"));
        assert!(q.matches("Water Rune vanilla"));
        assert!(!q.matches("Fire Rune modded"));
        assert!(!q.matches("Air Rune vanilla"));
    }

    #[test]
    fn empty_query_matches_everything() {
        let q = QueryExpr::parse("   ");
        assert!(q.is_empty());
        assert!(q.matches("anything"));
    }
}
